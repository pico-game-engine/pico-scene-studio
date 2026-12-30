"""Upgrade immutable inputs, test both recovery paths and reopen in a new Studio."""
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent/"examples"))
from play_examples import Studio

FIXTURE = HERE/"fixtures/legacy-project"


def hashes(folder):
    return {f.relative_to(folder): hashlib.sha256(f.read_bytes()).digest()
            for f in folder.rglob("*") if f.is_file()}


@contextmanager
def editor(work):
    env = dict(os.environ, HOME=str(work), QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1",
               XDG_CONFIG_HOME=str(work), XDG_DATA_HOME=str(work), APPDATA=str(work), LOCALAPPDATA=str(work))
    proc = subprocess.Popen([sys.argv[1], "--mcp", work], env=env,
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        yield Studio(proc)
    finally:
        proc.stdin.close()
        proc.wait(timeout=10)


def reject(studio, tool, **args):
    before = studio.call("studio.status")
    try:
        studio.call(tool, **args)
    except RuntimeError as err:
        assert str(err).startswith(tool+" failed."), err
    else:
        raise AssertionError((tool, args))
    assert studio.call("studio.status") == before


def dock_session(work):
    # Isolate native layout writes with XDG_CONFIG_HOME, as in layout_session.
    if not sys.platform.startswith("linux"):
        return
    folder = work/"dock-session"
    folder.mkdir()
    with editor(folder) as s:
        def arrange(panel, dock, **kw):
            return s.call("studio.panels", panel=panel, dock=dock, **kw)["dockGroups"]
        original = s.call("studio.panels")["dockGroups"]
        assert arrange("assets", "group", target="objects", preview=True) == original
        for bad in (dict(target="objects"), dict(target="missing"), dict(target="assets", open=True)):
            reject(s, "studio.panels", dock="group", panel="objects", **bad)
        assert s.call("studio.panels")["dockGroups"] == original
        group, = arrange("assets", "group", target="objects")
        assert group["members"] == ["SceneObjects", "AssetLibrary"] and group["active"] == "AssetLibrary"
        for bad in (dict(index=5), dict(index=-1), dict(index=1, target="objects")):
            reject(s, "studio.panels", dock="reorder", panel="assets", **bad)
        group, = arrange("terrain", "group", target="objects")
        assert group["active"] == "TerrainPanel"
        group, = arrange("objects", "reorder", index=2)
        assert group["members"] == ["AssetLibrary", "TerrainPanel", "SceneObjects"]
        assert arrange("assets", "collapse")[0]["collapsed"]
        assert not arrange("assets", "expand")[0]["collapsed"]
        assert arrange("objects", "detachGroup")[0]["floating"]
        assert not arrange("objects", "dockGroup", edge="right")[0]["floating"]
        saved = arrange("objects", "split", target="assets", edge="bottom")
        assert saved[0]["active"] == "TerrainPanel"
        s.call("studio.layout", operation="save", name="Groups", confirm=True)
        s.call("studio.layout", operation="reset", confirm=True)
        assert not s.call("studio.panels")["dockGroups"]
        mesh = dict(workspace="mesh", panel="AssetToolsPanel", target="AssetInspector", dock="group")
        reject(s, "studio.panels", **mesh)
        before = s.call("studio.panels", workspace="mesh")["dockGroups"]
        assert s.call("studio.panels", **mesh, preview=True)["dockGroups"] == before
        saved_mesh = s.call("studio.panels", **mesh, confirm=True)["dockGroups"]
        assert saved_mesh[0]["members"] == ["AssetInspector", "AssetToolsPanel"]
    with editor(folder) as s:
        s.call("studio.layout", operation="restore", name="Groups", confirm=True)
        state = s.call("studio.panels")
        assert state["dockGroups"] == saved and state["docks"]["TerrainPanel"]["group"] == saved[0]["id"]
        assert s.call("studio.panels", workspace="mesh")["dockGroups"] == saved_mesh
        assert s.call("studio.panels", panel="assets", open=True)["panels"]["assets"]
        assert not s.call("studio.panels", panel="assets", dock="separate")["dockGroups"]


def layout_session(work):
    # QSettings uses XDG_CONFIG_HOME for native storage on Linux.
    if not sys.platform.startswith("linux"):
        return
    folder = work/"layout-session"
    folder.mkdir()
    with editor(folder) as s:
        s.call("studio.view", view="Split")
        saved = s.call("studio.layout", operation="save", name="Split test", confirm=True)
        s.call("studio.view", view="3D View")
    with editor(folder) as s:
        restored = s.call("studio.layout", operation="restore", name="Split test", confirm=True)
        assert restored["view"] == "Split" and restored["ribbon"] == saved["ribbon"]

    # A directory in place of the settings file forces a write error even as root.
    blocked = work/"blocked-settings"
    (blocked/"PicoGameEngine"/"SceneStudio.conf").mkdir(parents=True)
    with editor(blocked) as s:
        before = s.call("studio.layout")["layouts"]
        reject(s, "studio.layout", operation="save", name="Unavailable", confirm=True)
        assert s.call("studio.layout")["layouts"] == before
        reject(s, "studio.panels", workspace="mesh", dock="group", panel="AssetToolsPanel",
               target="AssetInspector", confirm=True)
        assert not s.call("studio.panels", workspace="mesh")["dockGroups"]


def graph_session(work):
    folder = work/"graph-session"
    folder.mkdir()
    target = folder/"Rules.picoscene"
    trigger = dict(type="trigger", op="start")
    action = dict(type="action", op="add", value="coins=1", name="Same", input=0, note="keep")
    with editor(folder) as s:
        proc = s.process
        # A partial line, an invalid request and a notification must not consume
        # the following reply or cause the tool to run twice.
        proc.stdin.write('{"jsonrpc":"2.0",')
        proc.stdin.flush()
        proc.stdin.write('"method":"ping","id":[]}\n')
        s.send(dict(method="ping", id="bad", params=[]))
        s.send(dict(method="notifications/initialized"))
        s.send(dict(method="ping", id="ready"))
        invalid, params, ready = [json.loads(proc.stdout.readline()) for _ in range(3)]
        assert invalid["id"] is None and invalid["error"]["code"] == -32600
        assert params["id"] == "bad" and params["error"]["code"] == -32602
        assert ready["id"] == "ready" and ready["result"] == {}

        before = s.call("studio.status")["revision"]
        s.edit("graph.apply", nodes=[trigger, action])
        original = s.call("graph.list")
        root, leaf = original["nodes"]
        reject(s, "graph.append", revision=before, nodes=[action])
        for bad in (dict(x="wrong"), dict(group=0.5), dict(value=7), dict(join="maybe"),
                    dict(input=99), dict(nodeId=root["nodeId"]), dict(inputId=leaf["nodeId"])):
            reject(s, "graph.check", nodes=[root, dict(leaf, **bad)])
        for field in ("cue", "dialogue"):
            reject(s, "graph.update_node", revision=original["revision"], nodeId=leaf["nodeId"], **{field: {}})
        extra = dict(action, value="coins=2", inputId=root["nodeId"])
        plan = s.edit("graph.append", nodes=[extra], preview=True)
        assert s.call("graph.list") == original
        s.edit("graph.append", nodes=[extra])
        graph = s.call("graph.list", search="Same")
        assert graph["nodes"][:2] == original["nodes"] and graph["rules"] == plan["rules"]
        assert graph["matches"] == [1, 2]
        assert s.call("graph.list", search="#2 Same")["matches"] == [2]
        assert not s.call("graph.list", search="Same missing")["matches"]
        s.edit("graph.reorder", nodeId=graph["nodes"][2]["nodeId"], direction="earlier")
        assert s.call("graph.check")["rules"] == graph["rules"][::-1]
        s.edit("studio.undo")
        assert s.call("graph.list")["nodes"] == graph["nodes"]
        s.edit("studio.redo")
        s.edit("scene.save", path=target.name)
        saved = target.read_bytes()
        s.edit("graph.append", nodes=[extra])
        # Drop a client during a save request, before the delimiter.
        proc.stdin.write(json.dumps(dict(jsonrpc="2.0", id=91, method="tools/call",
            params=dict(name="scene.save", arguments=dict(overwrite=True,
                revision=s.call("studio.status")["revision"])))))
        proc.stdin.flush()
    assert proc.returncode == 0 and target.read_bytes() == saved
    stripped = json.loads(saved)
    del stripped["nodeLayout"]
    (folder/"Legacy.picoscene").write_text(json.dumps(stripped))
    with editor(folder) as fresh:
        fresh.call("scene.open", path=target.name)
        assert fresh.call("graph.list")["nodes"][1]["nodeId"] == graph["nodes"][2]["nodeId"]
        for path in (target.name, "Legacy.picoscene"):
            fresh.call("scene.open", path=path)
            assert fresh.call("graph.check")["rules"] == stripped["rules"]
        assert target.read_bytes() == saved

    # If the first response fails, never dispatch a queued write for that client.
    with editor(folder) as s:
        proc = s.process
        rev = s.call("studio.status")["revision"]
        proc.stdout.close()
        batch = [dict(id=1, method="ping"), dict(id=2, method="tools/call",
                 params=dict(name="scene.save", arguments=dict(path="Unexpected.picoscene", revision=rev)))]
        proc.stdin.write("".join(json.dumps(dict(item, jsonrpc="2.0"))+"\n" for item in batch))
        proc.stdin.flush()
    assert proc.returncode == 0 and not (folder/"Unexpected.picoscene").exists()


def inspect(s):
    info = s.call("project.inspect")
    rooms = {}
    for room in info["rooms"]:
        s.edit("project.open_level", room=room)
        graph = s.call("graph.list")
        doc = s.call("scene.inspect")["document"]
        rooms[room] = (doc["objects"], graph["rules"], graph["nodes"])
    s.edit("project.open_level", room=info["openingRoom"])
    return rooms


def play(s):
    s.call("play.start")
    try:
        state = s.call("play.input", key="E")["state"]
        assert state["counters"]["coins"] == 13, state
        return state["counters"], state["bag"]
    finally:
        s.call("play.stop")


def links(s):
    report = s.call("audio.shared")
    assert not report["issues"], report
    clip, = report["clips"]
    assert len(clip["uses"]) == 2
    assert len([n for n in report["nodes"] if not n["clipId"]]) == 2
    return [(n["room"], n["nodeId"], n["clipId"], n["clip"]) for n in report["nodes"]]


def migrate(work):
    original = hashes(FIXTURE)
    source = shutil.copytree(FIXTURE, work/"old")
    with editor(work) as s:
        coverage = s.call("studio.coverage")
        assert any(op["id"] == "workspace.restore" for op in coverage["operations"])
        s.call("project.open", path="old/Legacy.picoproject")
        prior = inspect(s)
        assert inspect(s) == prior  # Old props without objectId must survive repeated reads too.
        nodes = prior["rooms/entry.picoscene"][2]
        assert nodes[2]["levelCode"] == "coins += 3" and nodes[5]["code"] == "coins += 10"
        expected = play(s)
        s.edit("project.upgrade", path="copy")
        assert inspect(s) == prior and play(s) == expected
        linked = links(s)
        assert json.loads((work/"copy/copy.picoproject").read_text())["flow"] == json.loads(
            (source/"Legacy.picoproject").read_text())["flow"]
        for room, (_, _, graph) in prior.items():
            s.edit("project.open_level", room=room)
            s.edit("graph.update_node", nodeId=graph[0]["nodeId"], note="Room entry")
            s.edit("studio.undo")
            assert s.call("graph.list")["nodes"] == graph
            s.edit("studio.redo")
            s.edit("scene.save", overwrite=True)
            first = hashes(work/"copy")
            s.edit("scene.save", overwrite=True)
            assert hashes(work/"copy") == first
        after = inspect(s)
        assert links(s) == linked and play(s) == expected
        (work/"copy/assets/credits.txt").write_text("Museum")
        s.call("project.archive", path="saved.zip")
    assert hashes(FIXTURE) == hashes(source) == original
    fresh = work/"fresh"
    fresh.mkdir()
    shutil.copy(work/"saved.zip", fresh)
    with editor(fresh) as s:
        args = dict(path="saved.zip", destination="restored")
        preview = s.call("project.archive", **args)
        assert preview["indexed"] and not preview["written"] and not (fresh/"restored").exists()
        ticket = dict(confirm=True, digest=preview["digest"])
        reject(s, "project.archive", **args, confirm=True, digest="stale")
        reject(s, "project.archive", **dict(args, destination="../outside"), **ticket)
        result = s.call("project.archive", **args, **ticket)
        reject(s, "project.archive", **args, **ticket)
        s.call("project.open", path=result["project"])
        assert inspect(s) == after and links(s) == linked and play(s) == expected
    print("Legacy levels, node code, wires, identities, linked clips, two saves and fresh Play passed")


def damaged(work):
    with editor(work) as s:
        s.call("project.open", path="copy/copy.picoproject")
        baseline = inspect(s)
        broken = shutil.copytree(FIXTURE, work/"broken")
        (broken/"rooms/vault.picoscene").write_bytes(b"{")
        s.call("project.open", path="broken/Legacy.picoproject")
        reject(s, "project.upgrade", path="failed", revision=s.call("studio.status")["revision"])
        assert not (work/"failed").exists()
        s.call("project.open", path="copy/copy.picoproject")
        with zipfile.ZipFile(work/"saved.zip") as src:
            files = {k: src.read(k) for k in src.namelist()}
        legacy = {k: v for k, v in files.items() if k != "studio-checksums.json"}

        def archive(contents):
            with zipfile.ZipFile(work/"test.zip", "w") as out:
                for key, value in contents.items():
                    out.writestr(key, value)

        args = dict(path="test.zip", destination="test-copy")
        archive(legacy)
        reject(s, "project.archive", path="test.zip", destination="copy/nested")
        preview = s.call("project.archive", **args)
        assert not preview["indexed"]
        archive(files)
        reject(s, "project.archive", **args, confirm=True, digest=preview["digest"])
        (work/"test.zip").write_bytes((work/"saved.zip").read_bytes()[:-24])
        reject(s, "project.archive", **args)
        for contents in (dict(files, **{"../escaped.picoscene": b""}),
                         dict(files, **{"assets/credits.txt": b"different"}),
                         {k: v for k, v in files.items() if k != "assets/credits.txt"},
                         {k: v for k, v in legacy.items() if k != "rooms/vault.picoscene"},
                         {k: v for k, v in legacy.items() if not k.startswith("graphs/")},
                         dict(legacy, **{"rooms/vault.picoscene": b"{"})):
            archive(contents)
            reject(s, "project.archive", **args)
        assert not (work/"escaped.picoscene").exists() and not (work/"test-copy").exists()
        assert not list(work.glob(".studio-restore-*")) and not list(work.glob(".studio-upgrade-*"))
        assert inspect(s) == baseline
    print("Interrupted ZIP, stale preview, missing assets and rooms, changed files and unsafe paths rejected")


def snapshots(work):
    with editor(work) as s:
        s.call("project.open", path="copy/copy.picoproject")
        source = work/"copy/rooms/entry.picoscene"
        original = hashes(work/"copy")
        record = work/"copy/.studio/recovery/check.snapshot"
        scene = s.call("scene.inspect")["document"]
        scene["spawn"]["x"] = .2
        envelope = dict(file=str(source), project=str(work/"copy/copy.picoproject"))
        valid = json.dumps(envelope).encode()+b"\n"+json.dumps(scene).encode()
        record.write_bytes(valid)
        args = dict(path=str(record))
        before = s.call("studio.status")
        preview = s.call("studio.recovery", **args)
        assert preview["changes"] == ["spawn"] and s.call("studio.status") == before
        assert s.call("studio.recovery", **args) == preview
        args.update(revision=preview["revision"], digest=preview["digest"], confirm=True)
        record.write_bytes(valid+b" ")
        reject(s, "studio.recovery", **args)
        record.write_bytes(valid[:-12])
        reject(s, "studio.recovery", path=str(record))
        record.write_bytes(valid)
        assert s.call("studio.recovery", **args)["recovered"]
        reject(s, "scene.save", path=str(source), revision=s.call("studio.status")["revision"])
        s.edit("scene.save", path="Recovered.picoscene")
        assert hashes(work/"copy") == original
    with editor(work) as s:
        s.call("scene.open", path="Recovered.picoscene")
        assert s.call("scene.inspect")["document"] == scene
        play(s)
    print("Snapshot cancel, stale and damaged input, save to a new name and reopened Play passed")


def interrupted_publish(work):
    # Recreate an interrupted shared update with the first file committed.
    project = shutil.copytree(work/"copy", work/"interrupted")
    backup = ".studio/recovery/5c94b728-290c-4dd1-ac8a-a92d3d831572"
    marker = project/".studio/recovery/pending.json"
    files = {}
    original = hashes(project)
    for name in ("copy.picoproject", "rooms/entry.picoscene"):
        path = project/name
        prior = path.read_bytes()
        (project/backup/name).parent.mkdir(exist_ok=True, parents=True)
        (project/backup/name).write_bytes(prior)
        files[name] = dict(before=hashlib.sha256(prior).hexdigest(),
                           after=hashlib.sha256(prior + b" ").hexdigest())
    manifest = project/"copy.picoproject"
    manifest.write_bytes(manifest.read_bytes() + b" ")
    marker.write_text(json.dumps(dict(backup=backup.split("/")[-1], files=files)))
    with editor(work) as s:
        room = project/"rooms/entry.picoscene"
        saved = room.read_bytes()
        room.write_bytes(saved + b"  ")
        pending = hashes(project)
        reject(s, "project.open", path=str(manifest))
        assert hashes(project) == pending
        room.write_bytes(saved)
        s.call("project.open", path=str(manifest))
        restored = hashes(project)
        assert not marker.exists() and all(restored[path] == value for path, value in original.items())
        saved = manifest.read_bytes()
        doc = json.loads(saved)
        doc["sharedClips"] = {}
        manifest.write_text(json.dumps(doc))
        findings = s.call("studio.problems")["issues"]
        assert {i["path"] for i in findings if "shared clip" in i["message"]} == {
            "rooms/entry.picoscene", "rooms/vault.picoscene"}
        manifest.write_bytes(saved)
        assert not s.call("studio.problems")["issues"]
        links(s)
        play(s)
    print("Interrupted project publish restored, conflicting external change preserved")


def external_changes(work):
    with editor(work) as s:
        s.call("project.create", path="external", preset="room")
        base = work/"external"
        main = s.call("project.inspect")["currentRoom"]
        for command in ("studio.undo", "studio.redo"):
            reject(s, command, revision=s.call("studio.status")["revision"])
        s.edit("project.create_level", name="Extra")
        extra = s.call("project.inspect")["currentRoom"]
        s.edit("project.open_level", room=main)
        moved = "scenes/Moved.picoscene"
        (base/extra).rename(base/moved)
        reject(s, "project.organize", revision=s.call("studio.status")["revision"],
               operation="rename", room=extra, name="Ghost", confirm=True)
        info = s.call("project.inspect")
        assert set(info["rooms"]) == set(info["explorer"]["levels"]) == {main, moved}
        s.edit("project.organize", operation="rename", room=moved, name="Moved level", confirm=True)
        s.edit("project.remove_level", room=moved, confirm=True)
        assert moved not in json.loads((base/"external.picoproject").read_text())["explorer"]["levels"]
        file = base/main
        saved = file.read_bytes()
        s.edit("scene.place", asset="crate", x=1, z=2)
        edited = s.call("scene.inspect")["document"]
        file.write_bytes(saved + b" ")
        assert any("changed on disk" in i["message"] for i in s.call("studio.problems")["issues"])
        reject(s, "scene.save", revision=s.call("studio.status")["revision"], overwrite=True)
        assert file.read_bytes() == saved + b" " and s.call("scene.inspect")["document"] == edited
        file.write_bytes(saved)
        s.edit("scene.save", overwrite=True)
        assert not s.call("studio.status")["modified"]
    print("Explorer refresh, stale target, removal and external scene write conflict passed")


def sprites(work):
    # Generate a multi-room inline project from real Sprite Animator output.
    with editor(work) as s:
        s.call("project.create", path="adventure", preset="adventure")
        start = s.call("project.inspect")["openingRoom"]
        document = s.call("sprite.compose", source=dict(width=8, height=8, count=3),
                          edits=[dict(action="line", x=1, y=1, x2=5, y2=1, color="#ffff00", through=2)])["document"]

        def shared(action, **args):
            return s.edit("adventure.king", operation="editSprite", kind="shared",
                          action=action, confirm=True, **args)

        made = shared("publish", source=dict(document=document))
        clip = made["clip"]
        s.edit("scene.save", overwrite=True)
        s.edit("project.create_level", kind="adventure", name="Dock")
        dock = s.call("project.inspect")["currentRoom"]
        shared("placeShared", clip=clip)
        shared("placeShared", clip=clip)
        shared("detach", index=1)
        s.edit("scene.save", overwrite=True)
        legacy = work/"inline"
        (legacy/"scenes").mkdir(parents=True)
        for room in (start, dock):
            s.edit("project.open_level", room=room)
            s.call("scene.copy", path=str(legacy/room))
        (legacy/"Story.picoproject").write_text(json.dumps(dict(version=1, openingScene=start)))
        before = hashes(legacy)
        s.call("project.open", path="inline/Story.picoproject")
        s.edit("project.upgrade", path="new-story")
        changed = shared("editShared", clip=clip, edits=[dict(action="flipY", through=2)])
        assert changed["png"] != made["png"]
        s.edit("scene.save", overwrite=True)
        s.call("project.archive", path="Story.zip")
        assert before == hashes(legacy)
    fresh = work/"sprites"
    fresh.mkdir()
    shutil.copy(work/"Story.zip", fresh)
    with editor(fresh) as s:
        args = dict(path="Story.zip", destination="restored")
        plan = s.call("project.archive", **args)
        copy = s.call("project.archive", **args, confirm=True, digest=plan["digest"])
        s.call("project.open", path=copy["project"])
        s.edit("project.open_level", room=dock)
        linked, independent = [s.call("adventure.king", operation="sprite", kind="props", index=i)
                               for i in range(2)]
        assert linked["shared"] == clip and linked["png"] == changed["png"]
        assert "shared" not in independent and independent["png"] == made["png"]
    print("Shared sprite animation and detached placement survived a source edit and clean restore")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        for test in (migrate, damaged, snapshots, interrupted_publish, external_changes, sprites, graph_session, layout_session, dock_session):
            test(Path(folder))
