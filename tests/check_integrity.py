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
        for test in (migrate, damaged, snapshots, sprites):
            test(Path(folder))
