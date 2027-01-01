"""Launch Studio over stdio in an isolated workspace. No user project is touched."""

import base64
import hashlib
from contextlib import contextmanager
from copy import deepcopy
import json
import os
from pathlib import Path
import shutil
import subprocess
import struct
import sys
import tempfile
import time

root = Path(__file__).resolve().parents[1]
serial = 0
successful = set()


def rpc(method, **params):
    global serial
    serial += 1
    request = dict(jsonrpc="2.0", method=method, params=params, id=serial)
    server.stdin.write(json.dumps(request) + "\n")
    server.stdin.flush()
    reply = json.loads(server.stdout.readline())
    assert reply["id"] == serial and "result" in reply, reply
    return reply["result"]


def call(name, expect_error=False, /, **args):
    result = rpc("tools/call", name=name, arguments=args)
    assert result["isError"] == expect_error, (name, result["content"][0]["text"][:500])
    if not expect_error:
        successful.add(name)
    return result["structuredContent"]


@contextmanager
def reopened_archive(path):
    import zipfile

    global server
    with tempfile.TemporaryDirectory() as clean:
        with zipfile.ZipFile(path) as archive:
            archive.extractall(clean)
        original = server
        fresh = dict(
            os.environ,
            QT_QPA_PLATFORM="offscreen",
            XDG_CONFIG_HOME=clean,
            XDG_DATA_HOME=clean,
            HOME=clean,
            APPDATA=clean,
            LOCALAPPDATA=clean,
        )
        with subprocess.Popen(
            [sys.argv[1], "--mcp", clean],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            env=fresh,
            encoding="utf-8",
        ) as server:
            try:
                rpc(
                    "initialize",
                    protocolVersion="2025-11-25",
                    capabilities={},
                    clientInfo={"name": "clean", "version": "1"},
                )
                yield Path(clean)
            finally:
                server.stdin.close()
                server = original


def midi_originals(folder, edit):
    import zipfile

    call("project.create", path="originals", example="tiles")
    saved = {}
    for family, channel in (("music", 2), ("fx", 7)):
        # Two tempi, same-tick CCs and two uses of running status.
        tempo = bytes.fromhex("00ff510307a120 78ff5103061a80 78ff2f00")
        notes = bytes.fromhex(
            f"00b{channel}0735 000b40 1e9{channel}3c40 81483c00 00ff2f00"
        )
        raw = bytes.fromhex("4d546864000000060001000201e0")
        for track in (tempo, notes):
            raw += b"MTrk" + struct.pack(">I", len(track)) + track
        path = folder / (family + ".mid")
        path.write_bytes(raw)
        legacy = call("midi.read", path=path.name)["song"]
        call("midi.write", True, song=legacy, original=True, path="missing.mid")
        assert not (folder / "missing.mid").exists()
        song = call("midi.read", path=path.name, includeOriginal=True)["song"]
        path.unlink()
        assert song == dict(
            legacy, version=1, originalBase64=base64.b64encode(raw).decode()
        )
        for corrupt in (
            dict(version=2),
            dict(originalBase64="!!!"),
            dict(originalBase64="YWJj"),
        ):
            call(
                "midi.write",
                True,
                path="invalid.mid",
                song=dict(song, **corrupt),
                original=True,
            )
            assert not (folder / "invalid.mid").exists()
        edited = call("midi.notes", song=song, grid=120)["song"]
        expected = deepcopy(song)
        expected["tracks"][1][2][0] = 0
        expected["tracks"][1][3][0] = expected["tracks"][1][4][0] = 240
        assert edited == expected
        result = call(
            "midi.convert", song=edited, name="Pulse", stepMs=125, includeSource=True
        )
        args = dict(clip=result["clip"], source=result["source"], saveScene=True)
        tool = "audio." + family + ".add"
        before = call("graph.list")
        assert edit(tool, preview=True, **args)["editable"]
        assert call("graph.list") == before
        node = edit(tool, **args)["nodeId"]
        saved[family] = (node, raw, expected)
    call("project.archive", path="originals.zip")
    call("build.package", path="tones.zip")
    with zipfile.ZipFile(folder / "tones.zip") as package:
        for name in package.namelist():
            data = package.read(name)
            for _, raw, _ in saved.values():
                assert raw not in data and base64.b64encode(raw) not in data
    with reopened_archive(folder / "originals.zip") as clean:
        call("project.open", path="originals.picoproject")
        for family, (node, raw, expected) in saved.items():
            source = call("audio." + family + ".edit", nodeId=node)["source"]
            assert source["song"] == expected
            name = family + "-original.mid"
            call("midi.write", path=name, song=source["song"], original=True)
            call("midi.write", True, path=name, song=source["song"])
            assert (clean / name).read_bytes() == raw
            call("midi.write", path=family + ".mid", song=source["song"])
            assert (
                call("midi.read", path=family + ".mid")["song"]["tracks"]
                == expected["tracks"]
            )
    # Different original channels collapse to the same named game tones.
    # A standalone scene must keep the first original on preview and apply.
    standalone = folder / "original-collision.picoscene"
    shutil.copy(root / "examples/Gem Audio.picoscene", standalone)
    call("scene.open", path=standalone.name)

    def take(name, family):
        result = call("midi.convert", song=saved[family][2], name=name, arrange=True)
        return dict(clip=result["clip"], source=result["source"], saveScene=True)

    first, second = take("Same", "music"), take("Same", "fx")
    assert first["clip"] == second["clip"] and first["source"] != second["source"]
    first_id = edit("audio.fx.add", **first)["nodeId"]
    before = call("graph.list")
    disk = standalone.read_bytes()
    for preview in (True, False):
        issue = call(
            "audio.fx.add", True, revision=before["revision"], preview=preview, **second
        )
        assert "Rename" in issue["error"] and call("graph.list") == before
        assert standalone.read_bytes() == disk
    assert edit("audio.fx.add", preview=True, **first)["editable"]
    second_id = edit("audio.fx.add", **take("Other", "fx"))["nodeId"]
    call("scene.open", path=standalone.name)
    for node, family in ((first_id, "music"), (second_id, "fx")):
        original = call("audio.fx.edit", nodeId=node)["source"]["midi"]["song"]
        assert original == saved[family][2]
    print(
        "Music and FX archives retained original MIDI bytes and independent edited events",
        flush=True,
    )


def node_code(folder):
    # Rules-only levels receive stable IDs. Code and its scope survive the first layout save.
    sample = json.loads((root / "examples/Gem Audio.picoscene").read_text())
    sample.pop("nodeLayout", None)
    sample["tiles"]["rules"] = [
        ["start", "always", "", "add", "coins=1"],
        ["pickup", "always", "", "add", "coins=2"],
    ]
    file = folder / "Code.picoscene"
    file.write_text(json.dumps(sample))
    call("scene.open", path=file.name)
    before = call("graph.list")

    def update(index, reject=False, **fields):
        return call(
            "graph.update_node",
            reject,
            nodeId=before["nodes"][index]["nodeId"],
            revision=call("studio.status")["revision"],
            **fields,
        )

    assert before["nodes"][2]["builtInCode"] == "add(value)"
    view = call("graph.open_editor", index=2, editCode=True, preview=True)
    assert view["location"] == "#1 Add to counter"
    assert view["source"] == "coins += 1" and "coins=1" in view["rulePreview"]
    examples = {entry["label"]: entry["code"] for entry in view["choices"]}
    assert examples["coins"] == "coins += 1"
    assert examples["chime()"] == "chime()"
    assert examples["player.health"] == "if player.health < 25:\n    pass"
    update(2, code=examples["player.health"].replace("pass", examples["chime()"]), preview=True)
    call("graph.open_editor", True, index=999, editCode=True, preview=True)
    assert call("graph.list") == before
    update(2, True, code="import os")
    update(2, True, code="message(123)", codeScope="project")
    update(2, True, code="original()", resetCode=True)
    update(2, True, code='if flag("ready"):\ncoins += 10')
    preview = update(2, codeScope="level", code="coins += 3", preview=True)
    assert len(preview["affectedNodeIds"]) == 2 and call("graph.list") == before
    update(2, codeScope="level", code="coins += 3")
    script = "if player.health < 25:\n    coins += 50\nelse:\n    coins += 10"
    update(5, code=script)
    for i, body in [(2, "coins += 3"), (5, script)]:
        view = call("graph.open_editor", nodeId=before["nodes"][i]["nodeId"], editCode=True, preview=True)
        assert view["source"] == body
    draft = update(2, codeScope="level", code="coins += 4", preview=True)
    assert draft["affectedNodeIds"] == [before["nodes"][2]["nodeId"]]
    current = call("graph.list")
    assert (
        current["nodes"][5]["code"] == script
        and current["nodes"][2]["levelCode"] == "coins += 3"
    )
    assert call("graph.check", nodes=current["nodes"])["rules"] == current["rules"]
    update(5, resetCode=True)
    assert call("graph.list")["rules"][1][4] == "coins=3"
    call("studio.undo", revision=call("studio.status")["revision"])
    assert call("graph.list")["nodes"] == current["nodes"]
    call("scene.save", revision=call("studio.status")["revision"], overwrite=True)
    call("scene.new", revision=call("studio.status")["revision"])
    call("scene.open", path=file.name)
    assert call("graph.list")["nodes"] == current["nodes"]
    for hp, expected in [(15, 53), (70, 13)]:
        player = dict(
            ticks_ms=lambda: 0,
            ticks_add=lambda a, b: a + b,
            ticks_diff=lambda a, b: a - b,
            _ending="",
            _message="",
            _room="test",
        )
        exec((root / "scene/gameplay.py").read_text(), player)
        player["_hp"] = hp
        for event in ("start", "pickup"):
            assert player["_rules"](None, event, current["rules"], 0, set())
        assert player["_counters"]["coins"] == expected
    update(2, codeScope="level", resetCode=True)
    assert call("graph.list")["rules"][0][4] == "coins=1"
    step = call(
        "graph.add_step", revision=call("studio.status")["revision"], index=0, op="code"
    )
    added = call("graph.list")
    assert added["nodes"][step["index"]]["op"] == "code"
    ids = [step["nodeId"], added["nodes"][2]["nodeId"]]
    removal = dict(nodeIds=ids, revision=added["revision"])
    call("graph.remove", True, nodeIds=ids + ["missing"], revision=added["revision"])
    plan = call("graph.remove", preview=True, **removal)
    assert set(ids).issubset(plan["removedNodeIds"]) and len(plan["removedNodeIds"]) == 4
    assert call("graph.list") == added
    call("graph.remove", **removal)
    assert call("graph.list")["nodes"] == plan["nodes"]
    call("studio.undo", revision=call("studio.status")["revision"])
    assert call("graph.list")["nodes"] == added["nodes"]
    preview = call(
        "graph.update_node",
        revision=call("studio.status")["revision"],
        nodeId=step["nodeId"],
        code='coins += 1\nmessage("Treasure found")',
        preview=True,
    )
    assert preview["rules"][-1][3:] == ["message", "Treasure found"]
    for _ in range(2):
        call("studio.undo", revision=call("studio.status")["revision"])
    assert call("graph.list")["nodes"] == current["nodes"]
    print(
        "Node code, overrides, validation, Undo, reopen and player passed", flush=True
    )


def song_timeline(folder, edit):
    import zipfile

    call("project.create", path="timeline", example="tiles")
    before = call("graph.list")["rules"]
    controls = [dict(type="trigger", op="start", x=0, y=0)]
    for op, value in [
        ("music", "First|1000|440"),
        ("queueMusic", "Next|1000|330"),
        ("musicMarker", "4"),
        ("keepMusic", "on"),
        ("fadeIn", "1000"),
        ("fxPriority", "9"),
        ("fxCooldown", "500"),
        ("fxRepeat", "ignore"),
        ("sound", "Pickup|1000|880"),
        ("sound", "Step|100|220"),
    ]:
        controls.append(
            dict(
                type="action", op=op, value=value, input=0, x=260, y=len(controls) * 130
            )
        )
    edit("graph.apply", nodes=controls, preview=True)
    assert call("graph.list")["rules"] == before
    invalid = deepcopy(controls)
    invalid[3]["value"] = "0"
    call("graph.apply", True, revision=call("studio.status")["revision"], nodes=invalid)
    edit("graph.apply", nodes=controls)
    assert any(r[3] == "queueMusic" for r in call("graph.list")["rules"])
    edit("studio.undo")
    assert call("graph.list")["rules"] == before

    def arrange(data, op, reject=False, **fields):
        return call(
            "audio.arrange",
            reject,
            name="Pulse",
            source=data["source"],
            edit=dict(operation=op, **fields),
        )

    a = call("audio.arrange", clip="Pulse|125|441,0,441,0")
    assert a["source"]["arrangement"]["patterns"][0]["events"][0] == [441, 120, False]
    assert arrange(a, "repeat", pattern=0, index=0, count=2)["events"] == 6
    arp = arrange(a, "arpeggio", pattern=0, index=0, count=2, semitones=4)
    notes = arp["source"]["arrangement"]["patterns"][0]["events"]
    assert (
        notes[:3] == [[441, 40, False], [556, 40, False], [700, 40, False]]
        and notes[3][0] == 0
    )
    varied = arrange(a, "vary", pattern=0, index=0, count=4, semitones=1)
    assert all(
        n[0] == 0 or 416 <= n[0] <= 468
        for n in varied["source"]["arrangement"]["patterns"][0]["events"]
    )
    arrange(a, "arpeggio", True, pattern=0, index=0, semitones=13)
    a = arrange(a, "duplicate", pattern=0, label="Private verse")
    assert a["events"] == 8 and a["loopAudible"]
    unused = deepcopy(a["source"])
    unused["arrangement"]["patterns"][1]["events"] = [[440, 60]] * 252
    budget = call("audio.arrange", name="Pulse", source=unused)
    assert budget["events"] == budget["limits"]["events"] == 256
    assert (
        "Exceeded 256"
        in arrange(budget, "insert", True, pattern=0, index=0, hz=330, ticks=120)[
            "error"
        ]
    )
    tail = call("audio.arrange", clip="Tail|T1|500000:0:1|0,1|0:480;330:480")
    assert tail["audible"] and not tail["loopAudible"]
    args = dict(clip=tail["clip"], source=tail["source"], preview=True)
    failed = call(
        "audio.music.add", True, revision=call("studio.status")["revision"], **args
    )
    assert "inside the loop" in failed["error"]
    assert edit("audio.music.add", once=True, **args)["valid"]
    assert edit("audio.fx.add", **args)["valid"]
    a = arrange(a, "set", pattern=1, index=0, ticks=1920, hz=330)
    a = arrange(a, "set", pattern=1, index=1, ticks=240, hz=330, tie=True)
    a = arrange(a, "remove", pattern=1, index=2, count=2)
    before = a
    a = arrange(a, "quantize", pattern=1, index=1, grid=480)
    assert before["source"]["arrangement"]["patterns"][1]["events"][1][1] == 240
    for pos in range(1, 10):
        a = arrange(a, "place", pattern=1, position=pos)
    a = arrange(a, "markers", loopStart=1, loopEnd=9)
    a = arrange(a, "tempo", tempoUs=500123)
    assert a["events"] == 6 and a["loopStartTick"] == 480 and a["loopEndTick"] == 19680
    assert a["clip"].count("330:1920") == 1 and a["ticks"] == 22080
    assert a["limits"]["ppq"] == 480 and "Private verse" not in a["clip"]
    arrange(a, "markers", True, loopStart=1, loopEnd=11)
    arrange(a, "removePattern", True, pattern=1)
    arrange(a, "set", True, pattern=1, index=1, ticks=120, hz=440, tie=True)
    arrange(a, "removeUse", True, position=-1)
    reduced = arrange(a, "removeUse", position=1)
    assert len(reduced["source"]["arrangement"]["order"]) == 9
    long = deepcopy(a["source"])
    long["arrangement"]["patterns"][1]["events"] = [[440, 120]] * 253
    failure = call("audio.arrange", True, name="Pulse", source=long)
    assert "Private verse" in failure["error"] and "253" in failure["error"]
    call("audio.note", True, clip=a["clip"], step=0)
    call("midi.render", True, clip=a["clip"], startTick=a["ticks"], path="past.wav")
    call("midi.render", clip=a["clip"], startTick=480, path="cursor.wav")
    assert (folder / "cursor.wav").stat().st_size == 44 + 2 * (
        (22080 * 500123 * 22050) // 480000000 - (480 * 500123 * 22050) // 480000000
    )
    song = call("midi.from_clip", clip=a["clip"])["song"]
    assert len(call("midi.notes", song=song)["notes"]) == 11
    converted = call("midi.convert", song=song, name="Reimport", arrange=True)
    assert converted["ticks"] == 22080 and converted["source"]["midi"]["song"] == song
    notes = [[i * 120, data] for i in range(40) for data in ("903c64", "803c00")]
    for i in range(1, len(notes), 2):
        notes[i][0] += 120
    song = dict(format=0, division=480, tracks=[notes + [[4800, "ff2f"]]])
    full = call("midi.convert", song=song, name="Whole", arrange=True)
    for options in (
        dict(track=1),
        dict(track=-2),
        dict(channel=16),
        dict(channel=900),
        dict(channel="0"),
        dict(startMs=-1),
        dict(mode="unknown"),
    ):
        invalid = deepcopy(full["source"])
        invalid["midi"].update(options)
        call("audio.arrange", True, name="Whole", source=invalid)
        call(
            "audio.fx.add",
            True,
            revision=call("studio.status")["revision"],
            clip=full["clip"],
            source=invalid,
            preview=True,
        )
    assert full["events"] == 40 and full["durationMs"] == 5000
    for bad in ("Pulse|T1|0:0:1|0|441:8", "Pulse|T1|500000:0:1|1|441:480"):
        call(
            "audio.music.add",
            True,
            revision=call("studio.status")["revision"],
            clip=bad,
        )
    args = dict(clip=a["clip"], source=a["source"], saveScene=True)
    assert edit("audio.music.add", preview=True, **args)["valid"]
    node = edit("audio.music.add", **args)["nodeId"]
    edit("audio.fx.add", clip=full["clip"], source=full["source"], saveScene=True)
    call("project.archive", path="timeline.zip")
    call("build.package", path="score.zip")
    with zipfile.ZipFile(folder / "score.zip") as package:
        payload = package.read("picoware/apps/games/Game_timeline.dat")
        level = json.loads(payload.split(b"#@map ")[1])
        assert all(payload[at : at + 7] == b"#@tile " for at in level["frames"])
        for rule in level["rules"]:
            if rule[3] in ("sound", "music"):
                assert payload[rule[4] : rule[4] + 7] == b"#@clip "
        assert a["clip"].encode() in payload and full["clip"].encode() in payload
        assert (
            b"Private verse" not in payload
            and b"patterns" not in payload
            and b"tracks" not in payload
        )
    with reopened_archive(folder / "timeline.zip"):
        call("project.open", path="timeline.picoproject")
        assert call("audio.music.edit", nodeId=node)["source"] == a["source"]
        assert call("build.check")["rooms"] == 1
    print(
        "Arrangement edits, ties, limits, cursor, reusable playback and clean archive passed",
        flush=True,
    )


def shared_audio(folder, edit):
    import zipfile

    call("project.create", path="linked", example="exploration")
    rooms = call("project.inspect")["rooms"]
    latch = "Latch|80|784,1047"
    changed = "Gate|80|440,523"
    doors = []
    for room in rooms:
        edit("project.open_level", room=room)
        door = next(
            o for o in call("scene.objects")["objects"] if o["asset"] == "wooden-door"
        )
        result = edit(
            "audio.fx.add", trigger="success:" + door["id"], clip=latch, saveScene=True
        )
        doors.append(dict(room=room, nodeId=result["nodeId"]))
    extra = edit("audio.fx.add", trigger="pickup", clip=latch, saveScene=True)["nodeId"]
    assert not call("audio.shared")["clips"]

    def change(operation, **fields):
        args = dict(operation=operation, **fields)
        plan = edit("audio.shared", preview=True, **args)
        result = edit("audio.shared", confirm=True, digest=plan["digest"], **args)
        assert plan["files"] == result["files"] and plan.get("clipId") == result.get(
            "clipId"
        )
        return result

    def reject(**args):
        call("audio.shared", True, revision=call("studio.status")["revision"], **args)

    def state():
        report = call("audio.shared")
        assert not report["issues"], report
        return {n["nodeId"]: (n["clipId"], n["clip"]) for n in report["nodes"]}

    first, second = [d["nodeId"] for d in doors]
    plan = edit("audio.shared", operation="create", preview=True, **doors[0])
    assert not call("audio.shared")["clips"]
    reject(operation="create", confirm=True, digest=plan["digest"], **doors[1])
    shared = change("create", **doors[0])["clipId"]
    assert shared == plan["clipId"] and state()[second] == ("", latch)
    duplicate = change("duplicate", clipId=shared)["clipId"]
    assert (
        duplicate != shared
        and len({c["contentId"] for c in call("audio.shared")["clips"]}) == 1
    )
    music = change("create", family="music", clip="Unused|80|660")["clipId"]
    reject(operation="link", clipId=music, preview=True, **doors[1])
    reject(operation="link", clipId=shared, preview=True, room=rooms[0], nodeId=second)
    change("link", clipId=shared, **doors[1])
    reject(operation="remove", clipId=shared, preview=True)
    reject(operation="update", clipId=shared, clip="bad", preview=True)
    call(
        "audio.fx.edit",
        True,
        revision=call("studio.status")["revision"],
        nodeId=second,
        clip=changed,
    )
    assert len(change("update", clipId=shared, name="Door")["uses"]) == 2
    renamed = "Door|80|784,1047"
    assert state()[first] == state()[second] == (shared, renamed)
    assert state()[extra] == ("", latch)
    assert (
        next(c for c in call("audio.shared")["clips"] if c["clipId"] == duplicate)[
            "clip"
        ]
        == latch
    )
    edit("scene.save", overwrite=True)
    assert call("audio.fx.edit", nodeId=second)["clipId"] == shared
    assert edit("audio.shared", operation="locate", **doors[0])["nodeId"] == first
    assert call("project.inspect")["currentRoom"] == rooms[0]
    runtime = call("build.check")["runtime"]
    assert any(
        "SD payload" in row and "streamed on playback" in row for row in runtime
    ), runtime
    assert any("Automatic storage streaming" in row for row in runtime)
    call("build.package", path="together.zip")
    change("unique", **doors[1])
    change("update", clipId=shared, clip=changed)
    assert state()[first] == (shared, changed) and state()[second] == ("", renamed)
    change("remove", clipId=duplicate)
    change("undo")
    assert duplicate in {c["clipId"] for c in call("audio.shared")["clips"]}
    call("scene.copy", path="portable.picoscene")
    standalone = (folder / "portable.picoscene").read_text()
    assert (
        changed in standalone
        and "clipLinks" not in standalone
        and "$asset" not in standalone
    )
    call("project.archive", path="shared-source.zip")
    call("build.package", path="apart.zip")
    install = edit("build.install")
    ext = ".mpy" if install["compiled"] else ".py"
    assert (
        not install["installed"]
        and install["sdPath"] == "/sd/picoware/apps/games/Game_linked" + ext
    )
    assert install["dataPath"] == "/sd/picoware/apps/games/Game_linked.dat"
    for label in ("together", "apart"):
        with zipfile.ZipFile(folder / (label + ".zip")) as package:
            module = "picoware/apps/games/Game_linked" + ext
            records = "picoware/apps/games/Game_linked.dat"
            app = package.read(records)
            assert b"#@batch " in app
            for line in app.splitlines(keepends=True):
                if line.startswith(b"#@batch "):
                    raw = base64.b64decode(json.loads(line[8:])[2])
                    size = int.from_bytes(raw[:4], "big")
                    assert 0 < size <= 26 * 38 and size % 38 == 0
            assert renamed.encode() not in package.read(module)
            assert b"Unused|" not in app and shared.encode() not in app
            assert app.count(renamed.encode()) == 1
            if label == "together":
                assert b'#@clip ["Door|' in app
            else:
                assert changed.encode() in app
                assert hashlib.sha256(app).hexdigest() == install["dataDigest"]
            if os.environ.get("STUDIO_SHARED_CAPTURE"):
                # The two versions now intentionally share a Games entry.
                # Keep separate simulator aliases so both can run in one process.
                dest = Path(os.environ["STUDIO_SHARED_CAPTURE"]) / "sd/picoware/apps/games"
                dest.mkdir(parents=True, exist_ok=True)
                for entry in (module, records):
                    (dest / ("Game_" + label + Path(entry).suffix)).write_bytes(package.read(entry))
    expected = state()
    with reopened_archive(folder / "shared-source.zip"):
        call("project.open", path="linked.picoproject")
        assert state() == expected
        assert call("build.check")["rooms"] == 2
    print(
        "Shared door sounds, independent copies, Undo, packaging and clean archive passed",
        flush=True,
    )

    # A rules-only scene and a saved layout must resolve to the same song
    # without using editor preferences. Preserve MIDI through a linked rename.
    call("project.create", path="tiles-linked", example="tiles")
    song = call("midi.from_clip", clip=latch)["song"]
    music = call("midi.convert", song=song, name="Loop", track=0, includeSource=True)
    edit("audio.music.add", clip=music["clip"], source=music["source"], saveScene=True)
    edit("project.create_level", name="Next", duplicate=True)
    graph = call("flow.inspect")["graph"]
    graph["n1"]["to"][0] = "n2"
    graph["n2"] = dict(
        kind="level", scene="scenes/Next.picoscene", to=["", ""], x=450, y=0
    )
    edit("flow.save", graph=graph, overwrite=True)
    project = folder / "tiles-linked"
    main = project / "scenes/main.picoscene"
    doc = json.loads(main.read_text())
    del doc["nodeLayout"]
    main.write_text(json.dumps(doc))
    targets = {
        n["room"]: n["nodeId"]
        for n in call("audio.shared")["nodes"]
        if n["family"] == "music"
    }
    song_id = change("create", room=rooms[0], nodeId=targets[rooms[0]])["clipId"]
    change(
        "link",
        room="scenes/Next.picoscene",
        nodeId=targets["scenes/Next.picoscene"],
        clipId=song_id,
    )
    change("update", clipId=song_id, name="Chorus")
    edit("project.open_level", room=rooms[0])
    track = call("audio.music.edit", nodeId=targets[rooms[0]])
    assert track["source"] == music["source"] and track["clipId"] == song_id
    assert call("audio.shared", clipId=song_id)["clips"][0]["source"] == music["source"]
    call("project.archive", path="tiles-linked-source.zip")
    with zipfile.ZipFile(folder / "tiles-linked-source.zip") as archive:
        assert any(
            p.startswith("assets/audio/sources/")
            and json.loads(archive.read(p))["clip"] == track["clip"]
            for p in archive.namelist()
        )
    call("build.app", path="levels.py")
    app = (folder / "levels.py").read_bytes()
    assert app.count(b'#@clip ["Chorus|') == 1
    if os.environ.get("STUDIO_SHARED_CAPTURE"):
        shutil.copy(folder / "levels.py", os.environ["STUDIO_SHARED_CAPTURE"])
    manifest = project / "tiles-linked.picoproject"
    header = json.loads(manifest.read_text())
    content = header["sharedClips"][song_id]["asset"]["$asset"]
    asset = next(
        file
        for file in (project / "assets/audio/music").glob("*.picoasset")
        if json.loads(file.read_text())["assetId"] == content
    )
    moved = asset.rename(folder / "missing.picoasset")
    try:
        assert {
            n["room"]: n["nodeId"] for n in call("audio.shared")["issues"]
        } == targets
        reject(operation="update", clipId=song_id, name="NewName", preview=True)
    finally:
        moved.rename(asset)
    del header["sharedClips"][song_id]
    manifest.write_text(json.dumps(header))
    missing = call("audio.shared")["issues"]
    assert {row["room"]: row["nodeId"] for row in missing} == targets
    edit("audio.shared", operation="locate", room=rooms[0], nodeId=targets[rooms[0]])
    change("unique", room=rooms[0], nodeId=targets[rooms[0]])
    assert len(call("audio.shared")["issues"]) == 1
    change(
        "unique", room="scenes/Next.picoscene", nodeId=targets["scenes/Next.picoscene"]
    )
    assert not call("audio.shared")["issues"]
    shared = change("create", room=rooms[0], nodeId=targets[rooms[0]])["clipId"]
    edit("project.create_level", name="Copy", duplicate=True)
    reject(operation="undo", preview=True)
    assert (
        len(
            next(c for c in call("audio.shared")["clips"] if c["clipId"] == shared)[
                "uses"
            ]
        )
        == 2
    )
    print(
        "Saved and rules-only tile levels, MIDI sources and missing clip recovery passed",
        flush=True,
    )


def check_catalog(kind):
    graph = call("graph.list")
    for group in ("trigger", "condition", "action"):
        ids = [b["op"] for b in graph["catalog"] if b["type"] == group]
        assert ids == graph[group + "s"] and len(set(ids)) == len(ids)
    assert ("watch" in graph["triggers"]) == (kind == "room")
    assert ("step" in graph["triggers"]) == (kind == "tiles")
    for action in ("stomp", "stun", "travelPercent", "retryPost"):
        assert (action in graph["actions"]) == (kind == "tiles")
    assert ("fire" in graph["triggers"]) == (kind == "arena")
    if kind != "room":
        assert not graph["objectTriggers"] and all(
            "outcomes" not in b for b in graph["catalog"]
        )
    print(
        kind,
        "runtime and catalog counts",
        *[len(graph[key]) for key in ("triggers", "conditions", "actions")],
        flush=True,
    )


def node_regressions(edit):
    call("project.create", path="node-checks", example="exploration")
    props = call("scene.objects")["objects"]
    source, target, door = [
        next(p["id"] for p in props if p["asset"] == asset)
        for asset in ("crate", "wooden-table", "wooden-door")
    ]
    graph = call("graph.list")
    check_catalog("room")
    for obj in (source, target):
        edit("object.update", id=obj, properties={"name": "Twin"})
    graph = call("graph.list")
    first = next(b for b in graph["catalog"] if b["op"] == "watch")["firstActions"]
    assert set(first) == set(graph["actions"]) - {
        "return",
        "attach",
        "stream",
        "budget",
        "remember",
        "allow",
    }
    assert len(graph["objectTriggers"]) == 26
    assert (
        next(b for b in graph["catalog"] if b["op"] == "watch")["choices"]
        == graph["objectTriggers"]
    )
    for option in graph["objectTriggers"]:
        cfg = option["defaults"].copy()
        if "partnerId" in cfg:
            cfg["partnerId"] = target
        if "name" in cfg:
            cfg["name"] = "bell"
        preview = edit(
            "graph.add_step",
            objectId=source,
            trigger=cfg,
            op="add",
            value="count=1",
            preview=True,
        )
        assert preview["nodes"][-3]["trigger"] == dict(cfg, objectId=source)
    assert graph == call("graph.list")
    for bad in (
        dict(kind="collision", partnerId=source),
        dict(kind="enter", distanceCm=-1),
        dict(kind="hold", durationMs=2),
        dict(kind="signal", name="invalid signal"),
        dict(kind="look", angle=361),
    ):
        call(
            "graph.add_step",
            True,
            revision=graph["revision"],
            objectId=source,
            trigger=bad,
            op="chime",
            preview=True,
        )
    for action in first:
        result = edit(
            "graph.add_step",
            objectId=source,
            trigger=dict(kind="enter"),
            op=action,
            preview=True,
        )
        assert result["nodes"][-1]["objectIds"] == [source]
    assert call("graph.list") == graph
    created = edit(
        "graph.add_step",
        objectId=source,
        trigger=dict(kind="enter", distanceCm=375),
        op="message",
        value="Welcome",
    )
    trigger = created["triggerId"]
    before = call("graph.list")
    assert (
        call("graph.presets", nodeId=created["nodeId"])["wires"]["objectTriggers"]
        == graph["objectTriggers"]
    )
    wires = call("graph.presets", nodeId=trigger)["wires"]
    assert "objectTriggers" not in wires and wires["addOperations"]["action"] == first
    assert wires["addOperations"]["condition"] == graph["conditions"]
    assert wires["stepActions"] == first
    moved = edit("graph.add_step", nodeId=trigger, op="move", preview=True)
    assert moved["nodes"][-1]["value"].startswith(source + "|")
    call(
        "graph.add_step",
        True,
        revision=before["revision"],
        nodeId=trigger,
        op="budget",
        preview=True,
    )
    assert (
        call("graph.presets", nodeId=created["nodeId"])["wires"]["inputOperations"][
            "trigger"
        ]
        == graph["triggers"]
    )
    assert before["nodes"][-1]["objectIds"] == [source]
    assert (
        call("object.inspect", id=source)["name"]
        == call("object.inspect", id=target)["name"]
        == "Twin"
    )
    call(
        "object.update",
        True,
        revision=graph["revision"],
        id=source,
        properties={"name": "Stale"},
    )
    plan = edit("graph.remove", nodeIds=[trigger], scope="rule", preview=True)
    assert plan["removedNodeIds"] == [n["nodeId"] for n in before["nodes"][-3:]]
    assert call("graph.list") == before
    edit("graph.remove", nodeIds=[trigger], scope="rule")
    assert call("graph.list")["rules"] == graph["rules"]
    edit("studio.undo")
    assert call("graph.list")["nodes"] == before["nodes"]
    before = call("graph.list")
    call(
        "graph.add_step",
        True,
        revision=before["revision"],
        objectId=target,
        nodeId=trigger,
        op="watch",
        trigger=dict(kind="seen"),
    )
    change = dict(kind="hold", objectId=target)
    assert (
        edit("graph.update_node", nodeId=trigger, trigger=change, preview=True)[
            "trigger"
        ]["objectId"]
        == target
    )
    assert before == call("graph.list")
    edit("graph.add_step", nodeId=trigger, op="chime")
    wire = dict(
        nodeId=before["nodes"][-2]["nodeId"],
        objectId=target,
        trigger=dict(kind="leave"),
        op="watch",
    )
    preview = edit("graph.add_step", preview=True, **wire)
    assert preview["nodes"][-1]["trigger"]["kind"] == "leave"
    edit("graph.add_step", **wire)
    assert call("graph.list")["rules"] == preview["rules"]
    edit("studio.undo")
    edit("studio.undo")
    assert before["nodes"] == call("graph.list")["nodes"]
    edit(
        "graph.update_node",
        nodeId=trigger,
        trigger=dict(kind="collision", partnerId=target),
    )
    assert call("graph.list")["nodes"][-3]["trigger"]["partnerId"] == target
    assert call("graph.list")["nodes"][-1]["objectIds"] == [source, target]
    edit("studio.undo")
    assert call("graph.list")["rules"] == before["rules"]
    edit("studio.undo")
    assert call("graph.list")["rules"] == graph["rules"]
    edit("studio.undo")
    edit("studio.undo")
    print(
        "All object trigger previews, references, invalid inputs, edit and Undo passed",
        flush=True,
    )
    graph = call("graph.list")
    assert not next(b for b in graph["catalog"] if b["op"] == "attach")["outcomes"]
    call(
        "graph.add_step",
        True,
        revision=graph["revision"],
        objectId=door,
        outcome="success",
        op="attach",
        value=source,
        preview=True,
    )
    start = dict(type="trigger", op="start")

    def action(op, value, index=0):
        return dict(type="action", op=op, value=value, input=index)

    def lob(field):
        args = "0,400,0,150,1200,75,Player==Ball,contact,miss".split(",")
        args[field] = "arg.distance"
        return action("lob", source + "|" + ",".join(args))

    for field in range(6):
        call("graph.check", True, nodes=[start, lob(field)])
    call("graph.check", True, nodes=[start, action("allow", "")])
    machine = action("machine", source + "|idle;idle,use,active,missing,0")
    issues = call("graph.check", nodes=[start, machine])["issues"]
    assert "Missing handler for function:missing" in str(issues), issues
    callback = dict(type="trigger", op="function", value="missing")
    assert not call("graph.check", nodes=[start, machine, callback, action("add", "used=1", 2)])["issues"]
    cooldown = [
        start,
        dict(type="condition", op="cooldown", value="gate=500", input=0),
        action("add", "hit=1", 1),
        dict(type="trigger", op="timer", value="gate"),
        action("add", "bonus=1", 3),
    ]
    assert not call("graph.check", nodes=cooldown)["issues"]
    typed = [
        dict(type="trigger", op="function", value="shoot|distance:int|int"),
        lob(0),
        action("return", "0"),
    ]
    assert call("graph.check", nodes=typed)["valid"]
    call(
        "graph.check",
        True,
        nodes=[dict(typed[0], value="shoot|distance:item|int"), *typed[1:]],
    )
    assert call("graph.list") == graph
    for count in (32, 33):
        nodes = (
            [start]
            + [action("emit", "go")] * count
            + [
                dict(type="trigger", op="signal", value="go"),
                action("add", "received=1", count + 1),
            ]
        )
        assert bool(call("graph.check", nodes=nodes)["issues"]) == (count > 32)
        edit("graph.apply", nodes=nodes)
        assert call("play.start")["state"]["counters"]["received"] == 32
        call("play.stop")
    edit("graph.apply", nodes=cooldown)
    original = call("graph.list")["rules"]
    save = dict(name="Independent cooldown", indices=[1])
    assert edit("graph.save_group", preview=True, **save)["rules"] == original
    saved = edit("graph.save_group", confirm=True, **save)
    assert saved["rules"] == original
    preview = edit("graph.insert_preset", key=saved["key"], preview=True)["rules"]
    assert preview[2][2] == "gate_2=500" and preview[3][0] == "timer:gate_2"
    assert call("graph.list")["rules"] == original
    edit("graph.insert_preset", key=saved["key"])
    assert call("graph.list")["rules"] == preview
    edit("studio.undo")
    assert call("graph.list")["rules"] == original
    # Saving a sequence brings its completion logic. A second copy must
    # isolate both the implicit signal and the corresponding skip check.
    name = "LongIntroName"
    keys = [[0, "camera", 0, 0, 1.4, 0, 1], [750, "camera", 1, 0, 2, 0, 1]]
    nodes = [
        start,
        dict(
            type="action",
            op="cutscene",
            sequence=dict(name=name, duration=750, frames=keys),
            input=0,
        ),
        dict(type="trigger", op="signal", value=name + "Done"),
        dict(type="condition", op="equals", value=name + "Skipped=0", input=2),
        action("add", "watched=1", 3),
    ]
    edit("graph.apply", nodes=nodes)
    original = call("graph.list")
    saved = edit("graph.save_group", name="Scene ending", indices=[1], confirm=True)
    assert saved["rules"] == original["rules"]
    copy = edit("graph.insert_preset", key=saved["key"], preview=True)["rules"][-2:]
    alias = json.loads(copy[0][4])["name"]
    assert (
        alias != name
        and len(alias) <= 13
        and copy[1][:3] == ["signal:" + alias + "Done", "equals", alias + "Skipped=0"]
    )
    assert call("graph.list") == dict(original, revision=saved["revision"])
    # Both baked poses and editable tracks, including camera aim and locks.
    motion = dict(
        name="Motion",
        duration=750,
        frames=keys + [[0, source, 0, 0, 0, 0, 1], [750, source, 2, 0, 0, 0, 1]],
    )
    nodes[0] = dict(type="trigger", op="contact", value=source)
    nodes[1]["sequence"] = dict(
        name=name,
        duration=750,
        sources={"shot": motion},
        locked=[source],
        clips=[dict(source="shot", start=0, aim="object", target=source, bind=source)],
    )
    edit("graph.apply", nodes=nodes)
    original = call("graph.list")
    assembly = edit("object.behavior", id=source)["assembly"]
    assert len(assembly["rules"]) == 2
    params = dict(id=target, assembly=assembly)
    preview = edit("object.behavior", preview=True, **params)["changes"]["added"]
    assert call("graph.list") == original
    assert (
        edit("object.behavior", confirm=True, **params)["changes"]["added"] == preview
    )
    sequence = json.loads(preview[0][4])
    clip = sequence["clips"][0]
    assert clip["target"] == clip["bind"] == target and sequence["locked"] == [target]
    assert clip["source"] != "shot" and source not in preview[0][4]
    assert target in {f[1] for f in sequence["frames"]}
    assert target in {f[1] for f in sequence["sources"][clip["source"]]["frames"]}
    assert preview[1][:3] == [
        "signal:" + sequence["name"] + "Done",
        "equals",
        sequence["name"] + "Skipped=0",
    ]
    sequence["sources"][clip["source"]]["frames"][-1][2] = 3
    copy = next(
        n
        for n in call("graph.list")["nodes"]
        if n.get("sequence", {}).get("name") == sequence["name"]
    )
    edit("graph.update_node", nodeId=copy["nodeId"], sequence=sequence)
    assert call("graph.list")["rules"][:2] == original["rules"]
    edit("studio.undo")
    edit("studio.undo")
    assert call("graph.list")["nodes"] == original["nodes"]
    edit("studio.redo")
    applied = call("graph.list")["nodes"]
    first = call("project.inspect")["currentRoom"]
    edit("scene.save", overwrite=True)
    edit("project.create_level", name="Receiver")
    edit("graph.insert_preset", key=saved["key"])
    assert call("graph.list")["rules"] == saved["rules"]
    edit("scene.save", overwrite=True)
    edit("project.open_level", room=first)
    assert call("graph.list")["nodes"] == applied
    print(
        "Node limits, input validation, cutscene callbacks, retargeting and Undo passed",
        flush=True,
    )


def integer_routes(folder, edit):
    call("project.create", path="routing", example="tiles")
    check_catalog("tiles")
    edit("tiles.edit", sound=False)
    preset = next(
        p for p in call("graph.presets")["presets"] if p["name"] == "Item reward"
    )
    edit("graph.insert_preset", key=preset["key"])
    graph = call("graph.list")
    outer, inner = [n for n in graph["nodes"] if n["op"] == "call"]
    assert outer["arguments"]["item"] == {"item": "Coin"}
    assert inner["arguments"] == dict(
        prize="arg.item", qty="arg.amount", jingle="arg.fx"
    )
    args = dict(
        nodeId=inner["nodeId"],
        cases=[
            dict(value=0, name="Denied"),
            dict(value=1, name="Single"),
            dict(value=-1, name="Debt"),
        ],
        fallback="Bonus",
    )
    for bad in [
        dict(cases=[]),
        dict(cases=[dict(value=1.5, name="Fraction")]),
        dict(success="Granted"),
        dict(fallback="Denied"),
        dict(cases=[dict(value=0, name="A"), dict(value=0, name="B")]),
    ]:
        call(
            "graph.route_result", True, revision=graph["revision"], **dict(args, **bad)
        )
    call(
        "graph.set_arguments",
        True,
        revision=graph["revision"],
        nodeId=inner["nodeId"],
        arguments=dict(qty="arg.fx"),
    )
    call(
        "graph.set_arguments",
        True,
        revision=graph["revision"],
        nodeId=inner["nodeId"],
        arguments=dict(jingle="arg.item"),
    )
    call(
        "graph.set_arguments",
        True,
        revision=graph["revision"],
        nodeId=outer["nodeId"],
        arguments=dict(item={"item": "A,B"}),
    )
    assert (
        edit("graph.route_result", nodeId=inner["nodeId"], preview=True)["success"]
        == "onSuccess"
    )
    preview = edit("graph.route_result", preview=True, **args)
    assert preview["cases"] == args["cases"] and not preview["issues"], preview[
        "issues"
    ]
    assert call("graph.list") == graph
    edit("graph.route_result", **args)
    routed = call("graph.list")
    assert routed["rules"] == preview["rules"]
    assert (
        next(n for n in routed["nodes"] if n["nodeId"] == inner["nodeId"])["arguments"]
        == inner["arguments"]
    )
    edit("studio.undo")
    assert call("graph.list")["nodes"] == graph["nodes"]
    edit("studio.redo")
    assert call("graph.list")["nodes"] == routed["nodes"]
    edit(
        "graph.set_arguments",
        nodeId=outer["nodeId"],
        arguments={"item": {"item": "Gold token"}, "amount": 2},
    )
    save = dict(name="Routed reward", nodeIds=[outer["nodeId"]])
    group = edit("graph.save_group", preview=True, **save)
    assert group["key"] not in [p["key"] for p in call("graph.presets")["presets"]]
    assert edit("graph.save_group", confirm=True, **save)["rules"] == group["rules"]
    call(
        "graph.save_group",
        True,
        revision=call("studio.status")["revision"],
        confirm=True,
        **save,
    )
    assert not call("scene.inspect")["document"]["tiles"]["sound"]
    edit("scene.save", overwrite=True)
    call("build.app", path="routed.py")
    if os.environ.get("STUDIO_ROUTE_CAPTURE"):
        shutil.copy(folder / "routed.py", os.environ["STUDIO_ROUTE_CAPTURE"])
    app = (folder / "routed.py").read_text()
    assert "nodeLayout" not in app and "Routed reward" not in app
    assert (root / "scene/gameplay.py").read_text() in app
    edit("project.create_level", name="Reuse")
    blank = call("tiles.inspect")
    assert blank["gems"] == 0 and blank["map"]["plain"] and not blank["goalText"]
    catalog = call("tiles.inspect", library=True)
    builtins = [row for row in catalog["library"] if row["category"] != "Project"]
    assert len(builtins) == len({row["pixels"] for row in builtins}) == 450
    assert any(row["name"] == "Rocket" and row["category"] == "Space" for row in builtins)
    grass = next(row for row in builtins if row["name"] == "Grass")
    assert len(catalog["mapTiles"]) == 255 and not catalog["brush"]["active"]
    assert call("studio.panels", panel="tileAssets", open=True)["panels"]["tileAssets"]
    assert not call("studio.panels", panel="tileAssets", toggle=True)["panels"]["tileAssets"]
    rocket = next(row for row in builtins if row["name"] == "Rocket")
    slot = dict(slot=3, pixels=rocket["pixels"])
    plan = edit("tiles.edit", assign=slot, preview=True)
    assert plan["changed"] and not plan["requiresReview"] and call("tiles.inspect") == blank
    assert edit("tiles.edit", assign=slot)["brush"]["slot"] == 3
    saved = call("tiles.inspect", library=True)
    assert saved["mapTiles"][2]["cells"] == 0 and saved["mapTiles"][2]["pixels"] == slot["pixels"]
    swap = dict(slot=3, pixels=grass["pixels"])
    assert edit("tiles.edit", assign=swap, preview=True)["requiresReview"]
    call("tiles.edit", True, revision=saved["revision"], assign=swap)
    call("tiles.edit", True, revision=saved["revision"], assign=dict(slot=0,pixels=slot["pixels"]))
    assert call("tiles.inspect", library=True)["mapTiles"] == saved["mapTiles"]
    assert edit("tiles.edit", assign=dict(**swap,replace=True))["brush"]["pixels"] == grass["pixels"]
    edit("studio.undo")
    assert call("tiles.inspect", library=True)["mapTiles"] == saved["mapTiles"]
    edit("studio.undo")
    assert call("tiles.inspect")["map"] == blank["map"]
    assert edit("tiles.edit", brush=dict(mark="#"))["brush"]["mark"] == "#"
    assert edit("tiles.edit", brush=dict(pick=blank["start"]), preview=True)["brush"]["mark"] == "P"
    assert call("tiles.inspect", library=True)["brush"]["mark"] == "#"
    assert edit("tiles.edit", brush=dict(pick=blank["start"]))["brush"]["mark"] == "P"
    edit("tiles.edit", brush=dict(active=False))
    catalog = call("tiles.inspect", library=True)
    call("tiles.edit", True, revision=catalog["revision"], brush=dict(pick=[-1,0]))
    blank = call("tiles.inspect")
    choice = dict(pixels=grass["pixels"], layer="Foreground")
    preview = edit("tiles.edit", brush=choice, preview=True)["brush"]
    assert preview["pending"] and preview["slot"] == 1
    assert call("tiles.inspect", library=True)["brush"] == catalog["brush"]
    call("tiles.edit", True, revision=catalog["revision"], brush=dict(slot=256))
    call("tiles.edit", True, revision=catalog["revision"], brush=dict(pixels="invalid"))
    assert edit("tiles.edit", brush=choice)["brush"] == preview
    assert call("tiles.inspect", library=True)["brush"] == preview
    assert not edit("tiles.edit", brush=dict(active=False))["brush"]["active"]
    assert call("tiles.inspect") == blank
    stroke = dict(sprites=[dict(frame=10, pixels=grass["pixels"])],
                  strokes=[dict(layer="Foreground", mark="1", x=1, y=1)])
    painted = edit("tiles.edit", preview=True, **stroke)
    assert call("tiles.inspect") == blank
    assert edit("tiles.edit", **stroke)["map"] == painted["map"]
    assert call("tiles.inspect", library=True)["mapTiles"][0]["cells"] == 1
    picked = edit("tiles.edit", brush=dict(pick=[1,1]))["brush"]
    assert picked["slot"] == 1 and picked["layer"] == "Foreground"
    edit("studio.undo")
    assert call("tiles.inspect")["map"] == blank["map"]
    x, y = blank["start"]
    edit("tiles.edit", strokes=[dict(layer="Gameplay", mark="*", x=x + 3, y=y)])
    edit(
        "graph.apply",
        nodes=[
            dict(type="trigger", op="start", x=0, y=0),
            dict(type="action", op="after", value="expiry=30000", input=0, x=222, y=0),
            dict(type="trigger", op="timer", value="expiry", x=0, y=150),
            dict(type="action", op="message", value="Expired", input=2, x=222, y=150),
        ],
    )
    edit("graph.insert_preset", key=group["key"])
    edit("scene.save", overwrite=True)
    info = call("project.inspect")
    edit("project.open_level", room=info["openingRoom"])
    edit("project.open_level", room=info["currentRoom"])
    reused = call("graph.list")
    assert reused["rules"][2:] == group["rules"]
    outer = next(
        n
        for n in reused["nodes"]
        if n["op"] == "call" and n["value"].startswith("pickupReward|")
    )
    assert outer["arguments"]["item"] == {"item": "Gold token"}
    assert outer["arguments"]["fx"]["clip"] == "Coin|80|784,1047"
    assert not call("scene.inspect")["document"]["tiles"]["sound"]

    def wait_debug(paused=False):
        for _ in range(300):
            s = call("play.inspect")
            if s["debug"]["paused"] == paused and (paused or not s["debug"]["pending"]):
                return s
            time.sleep(0.01)
        raise AssertionError(s["debug"])

    for amount, outcome, branch in [
        (2, 2, "Bonus"),
        (1, 1, "Single"),
        (0, 0, "Denied"),
    ]:
        edit(
            "graph.set_arguments", nodeId=outer["nodeId"], arguments={"amount": amount}
        )
        rules = call("graph.list")["rules"]
        if amount == 2:
            row = next(i + 1 for i, r in enumerate(rules) if r[0] == "function:Bonus")
            edit("play.breakpoint", row=row)
        call("play.start")
        wait_debug()
        for n, key in enumerate(["Return", "Right", "Right", "Right"]):
            call("play.input", key=key)
            if n < 3:
                wait_debug()
        if amount == 2:
            paused = wait_debug(True)
            assert paused["debug"]["row"] == row and paused["traceRow"] == row
            assert paused["effect"] == "Coin|80|784,1047"
            assert paused["state"]["bag"] == {"Gold token": 2}
            assert any(
                n["label"] == "local.grante = 2" for n in paused["liveValues"]
            ), paused["liveValues"]
            assert 0 < paused["state"]["timers"]["expiry"][0] <= 30000
            call("play.breakpoint", operation="clear")
        state = wait_debug()
        assert state["state"]["counters"]["local.reward"] == outcome
        assert state["state"]["bag"] == ({"Gold token": amount} if amount else {})
        assert bool(state["effect"]) == bool(amount)
        assert sum(" → message " in t for t in state["trace"]) == 1, state["trace"]
        assert any(" → message " + branch in t for t in state["trace"])
        call("play.stop")
        # Observe the actual SD dispatcher without changing its exported code.
        player = dict(
            ticks_ms=lambda: 0,
            ticks_add=lambda a, b: a + b,
            ticks_diff=lambda a, b: a - b,
            _ending="",
            _message="",
            _room="test",
        )
        exec((root / "scene/gameplay.py").read_text(), player)
        calls = []
        dispatch = player["_dispatch"]

        def trace(vm, event, *args):
            calls.append(event)
            return dispatch(vm, event, *args)

        player["_dispatch"] = trace
        bag = set()
        assert player["_rules"](None, "start", rules, 0, bag)
        assert player["_rules"](None, "pickup", rules, 1, bag)
        assert player["_quantity"](bag, "Gold token") == amount
        assert (
            player["_counters"]["local.reward"] == outcome
            and player["_message"] == branch
        )
        assert player["_timers"]["expiry"] == (30000, 0)
        if amount:
            assert player["_tracks"]["sound"][1] == [784, 1047]
        else:
            assert "sound" not in player["_tracks"]
        desktop = [
            line.split(" → ", 1)[1].removeprefix("Else ")
            for line in reversed(state["trace"])
            if " → " in line
        ]
        assert [a[5:].split("|")[0] for a in desktop if a.startswith("call ")] == [
            name.split("|")[0][9:] for name in calls if name.startswith("function:")
        ], (desktop, calls)
        assert calls[-1] == "function:" + branch
    # Forward four inputs, including both clip types and a numeric expression.
    # Writing the second case's value in the first exit must not run both.
    extra = []

    def rule(event, op, value):
        i = len(extra)
        extra.extend(
            [
                dict(
                    type="trigger",
                    op="function" if event else "start",
                    value=event,
                    x=0,
                    y=i * 80,
                ),
                dict(type="action", op=op, value=value, input=i, x=222, y=i * 80),
            ]
        )

    outer_sig = "outer|n:int,b:bool,tune:music,fx:fx|int"
    inner_sig = "inner|n:int,tune:music,fx:fx|int"
    rule("", "call", "outer|-3,1,music@Loop@125@262.330,fx@Coin@80@784.1047|result")
    rule(outer_sig, "call", "inner|arg.n+arg.b,arg.tune,arg.fx|local.x")
    rule(outer_sig, "return", "local.x")
    rule(inner_sig, "music", "arg.tune")
    rule(inner_sig, "sound", "arg.fx")
    rule(inner_sig, "return", "arg.n")
    edit("graph.apply", nodes=extra)
    edit(
        "graph.route_result",
        index=3,
        cases=[dict(value=-2, name="Neg"), dict(value=1, name="Second")],
        fallback="Other",
    )
    hit = next(
        n
        for n in call("graph.list")["nodes"]
        if n["op"] == "message" and n["owner"] == "Neg"
    )
    edit("graph.update_node", nodeId=hit["nodeId"], op="set", value="local.x=1")
    call("play.start")
    wait_debug()
    call("play.input", key="Return")
    checked = wait_debug()
    assert (
        checked["music"] == "Loop|125|262,330"
        and checked["effect"] == "Coin|80|784,1047"
    )
    assert checked["state"]["counters"]["result"] == 1
    assert not any(" → message " in t for t in checked["trace"])
    call("play.stop")
    edit("scene.save", overwrite=True)
    print(
        "Integer routing, forwarded inputs, cross-scene reuse and SD playback passed",
        flush=True,
    )


def routed_callbacks(folder, edit):
    call("project.create", path="callbacks", example="tiles")
    nodes = []

    def rule(event, op, value):
        i = len(nodes)
        trigger, _, arg = event.partition(":")
        nodes.extend(
            [
                dict(type="trigger", op=trigger, value=arg, x=0, y=i * 80),
                dict(type="action", op=op, value=value, input=i, x=222, y=i * 80),
            ]
        )

    rule("start", "call", "outer|1|result")
    rule("function:outer|n:int|int", "call", "reward|arg.n|code")
    rule("function:outer|n:int|int", "calc", "observed=paid")
    rule("function:outer|n:int|int", "return", "code")
    rule("function:reward|amount:int|int", "emit", "first")
    rule("function:reward|amount:int|int", "return", "arg.amount")
    rule("signal:first", "set", "sent=1")
    rule("signal:accepted", "calc", "paid=sent+1")
    rule("signal:accepted", "after", "release=100")
    rule("timer:release", "call", "credit")
    rule("function:credit", "add", "coins=1")
    rule("signal:unused", "message", "Unrelated")
    edit("graph.apply", nodes=nodes)
    choices = call("graph.open_editor", index=3, editCode=True, preview=True)["choices"]
    examples = {entry["label"]: entry["code"] for entry in choices}
    assert examples["reward"] == 'call("reward|0|local.result")'
    assert "outer" not in examples and "Unrelated" not in examples
    assert "observed" in examples and "arg.n" in examples
    choices = call("graph.open_editor", index=7, editCode=True, preview=True)["choices"]
    examples = {entry["label"]: entry["code"] for entry in choices}
    assert examples["arg.n"] == 'return("arg.n")' and "pass" not in examples
    call("graph.update_node", index=7, code=examples["arg.n"], preview=True,
         revision=call("studio.status")["revision"])
    edit(
        "graph.route_result",
        index=3,
        cases=[dict(value=1, name="Single")],
        fallback="Other",
    )
    hit = next(
        n
        for n in call("graph.list")["nodes"]
        if n["op"] == "message" and n["owner"] == "Single"
    )
    edit("graph.update_node", nodeId=hit["nodeId"], op="emit", value="accepted")

    def check_play():
        call("play.start")
        state = call("play.input", key="Return")
        for _ in range(150):
            if state["state"]["counters"].get("coins"):
                break
            time.sleep(0.01)
            state = call("play.inspect")
        assert state["state"]["counters"] == dict(
            result=1, code=1, observed=0, sent=1, paid=2, coins=1
        ), state["trace"]
        call("play.stop")

    check_play()
    original = call("graph.list")
    save = dict(name="Delayed reward", indices=[1])
    preview = edit("graph.save_group", preview=True, **save)
    assert preview["rules"] == [r for r in original["rules"] if r[0] != "signal:unused"]
    assert preview["revision"] == original["revision"]
    saved = edit("graph.save_group", confirm=True, **save)
    assert (
        saved["revision"]
        == original["revision"] + 1
        == call("studio.status")["revision"]
    )
    call("graph.insert_preset", True, revision=original["revision"], key=saved["key"])
    for mode in [dict(preview=True), dict(confirm=True)]:
        call(
            "graph.save_group",
            True,
            revision=saved["revision"],
            name="DELAYED REWARD",
            indices=[1],
            **mode,
        )
    assert call("studio.status")["revision"] == saved["revision"]
    edit("scene.save", overwrite=True)
    edit("project.create_level", name="Receiver")
    nodes.clear()
    # Existing handlers with the same names must not run for the copy.
    rule("signal:accepted", "set", "wrong=1")
    rule("timer:release", "set", "wrong=2")
    edit("graph.apply", nodes=nodes)
    base = call("graph.list")["rules"]
    edit("graph.insert_preset", key=saved["key"])
    copied = call("graph.list")["rules"]
    assert any(r[0] == "signal:accepted_2" for r in copied)
    assert any(r[0] == "timer:release_2" for r in copied)
    edit("studio.undo")
    assert call("graph.list")["rules"] == base
    edit("studio.redo")
    edit("scene.save", overwrite=True)
    info = call("project.inspect")
    edit("project.open_level", room=info["openingRoom"])
    edit("project.set_opening", room=info["currentRoom"], overwrite=True)
    assert call("graph.list")["rules"] == copied
    check_play()
    player = dict(
        ticks_ms=lambda: 0,
        ticks_add=lambda a, b: a + b,
        ticks_diff=lambda a, b: a - b,
        _ending="",
        _message="",
        _room="test",
    )
    exec((root / "scene/gameplay.py").read_text(), player)
    player["_trigger"] = lambda vm, event: player["_rules"](vm, event, copied, 0, set())
    assert player["_trigger"](None, "start")
    assert player["_counters"] == dict(result=1, code=1, observed=0, sent=1, paid=2)
    player["ticks_ms"] = lambda: 100
    assert (
        player["_tick_timers"](None)
        and player["_counters"]["coins"] == 1
        and "wrong" not in player["_counters"]
    )
    call("build.app", path="callbacks.py")
    if os.environ.get("STUDIO_ROUTE_CAPTURE"):
        shutil.copy(folder / "callbacks.py", os.environ["STUDIO_ROUTE_CAPTURE"])
    # Older editors could leave two distinct group assets under one name.
    # Preserve both, but never let the ambiguous old key choose one by order.
    graphs = folder / "callbacks/graphs"
    prior = next(
        r
        for r in (json.loads(f.read_text()) for f in graphs.glob("*.picoasset"))
        if r["category"] == "group" and r["name"] == save["name"]
    )

    def compact(value):
        return json.dumps(
            value, ensure_ascii=False, sort_keys=True, separators=(",", ":")
        ).encode()

    changed = next(n for n in prior["data"]["nodes"] if n[1] == "add")
    changed[2] = "coins=3"
    prior["assetId"] = hashlib.sha256(compact(["group", prior["data"]])).hexdigest()
    (graphs / "legacy-reward.picoasset").write_bytes(compact(prior))
    legacy = [
        p
        for p in call("graph.presets")["presets"]
        if p["name"].startswith(save["name"])
    ]
    assert (
        len(legacy)
        == len({p["key"] for p in legacy})
        == len({p["name"] for p in legacy})
        == 2
    )
    call(
        "graph.insert_preset",
        True,
        key=saved["key"],
        revision=call("studio.status")["revision"],
    )
    versions = set()
    for p in legacy:
        rows = edit("graph.insert_preset", key=p["key"], preview=True)["rules"][
            len(copied) :
        ]
        versions.update(r[4] for r in rows if r[3] == "add")
    assert versions == {"coins=1", "coins=3"}
    print(
        "Routed signals, timer reuse, isolation and save revisions passed", flush=True
    )


def modules():
    # Original, sample-free test patterns. Four consecutive notes on channel one.
    xm = b"Extended Module: " + b"Studio".ljust(20) + b"\x1a" + b"Studio".ljust(20)
    xm += struct.pack("<HI8H", 0x104, 276, 1, 0, 2, 1, 1, 1, 6, 125) + bytes(256)
    rows = b"".join(bytes([key]) + bytes(9) for key in [49, 53, 56, 61])
    yield "xm", xm + struct.pack("<IBHH", 9, 0, 4, len(rows)) + rows + bytes(
        [29]
    ) + bytes(28)
    mod = bytearray(1084 + 1024)
    mod[950] = 1
    mod[1080:1084] = b"M.K."
    for row, period in enumerate([428, 339, 285, 214]):
        struct.pack_into(">H", mod, 1084 + row * 16, period)
    yield "mod", mod
    it = bytearray(198)
    it[:4] = b"IMPM"
    struct.pack_into(
        "<8H6B", it, 32, 2, 0, 0, 1, 0x214, 0x200, 1, 0, 128, 48, 6, 125, 128, 0
    )
    it[64:128] = bytes([32] * 64)
    it[128:192] = bytes([64] * 64)
    it[193] = 255
    struct.pack_into("<I", it, 194, len(it))
    rows = b"".join(bytes([129, 1, key, 0]) for key in [60, 64, 67, 72])
    yield "it", it + struct.pack("<HHI", len(rows), 4, 0) + rows
    s3m = bytearray(112)
    s3m[28:30] = bytes([26, 16])
    struct.pack_into("<6H", s3m, 32, 2, 0, 1, 0, 0x1320, 1)
    s3m[44:52] = b"SCRM" + bytes([64, 6, 125, 48])
    s3m[65:96] = bytes([255] * 31)
    s3m[97:100] = bytes([255, 7, 0])
    rows = b"".join(bytes([32, key, 0, 0]) for key in [80, 84, 87, 96]) + bytes(60)
    yield "s3m", s3m + struct.pack("<H", len(rows) + 2) + rows


with tempfile.TemporaryDirectory() as work:
    # Use one workspace spelling even when Windows supplies an 8.3 TEMP alias.
    folder = Path(work).resolve()
    work = str(folder)
    shutil.copy(root / "examples/Gem Audio.picoscene", folder)
    env = dict(
        os.environ,
        QT_QPA_PLATFORM="offscreen",
        XDG_CONFIG_HOME=work,
        XDG_DATA_HOME=work,
        HOME=work,
        APPDATA=work,
        LOCALAPPDATA=work,
    )
    server = subprocess.Popen(
        [sys.argv[1], "--mcp", work],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        env=env,
        encoding="utf-8",
    )
    try:
        rpc(
            "initialize",
            protocolVersion="2025-11-25",
            capabilities={},
            clientInfo={"name": "test", "version": "1"},
        )
        if sys.argv[2:] == ["--replay-fixtures"]:

            def replay_edit(tool, **fields):
                return call(tool, revision=call("studio.status")["revision"], **fields)

            integer_routes(folder, replay_edit)
            routed_callbacks(folder, replay_edit)
            shared_audio(folder, replay_edit)
            sys.exit(0)
        # Standalone startup and conversion keep the exact live level.
        initial = call("project.inspect")
        assert (
            initial["standalone"]
            and not initial["rooms"]
            and not call("scene.objects")["objects"]
        )
        assert [i["name"] for i in initial["explorer"]["items"]] == ["Untitled"]

        def first_edit(tool, **fields):
            return call(tool, revision=call("studio.status")["revision"], **fields)

        first_edit("scene.place", asset="crate", x=2, z=1)
        placed = call("scene.objects")["objects"][0]["id"]
        item = next(
            i
            for i in call("project.inspect")["explorer"]["items"]
            if i.get("objectId") == placed
        )
        assert item["selectable"] and item["objectNodes"]
        call("scene.select", id=placed)
        first_edit("scene.remove", preview=True)
        assert call("scene.objects")["objects"][0]["id"] == placed
        first_edit("studio.undo")
        assert not call("scene.objects")["objects"]
        first_edit("studio.redo")
        call(
            "project.from_scene",
            True,
            revision=call("studio.status")["revision"],
            path="../invalid",
        )
        assert (
            call("studio.status")["modified"] and call("project.inspect")["standalone"]
        )
        first_edit("project.from_scene", path="FirstProject")
        first_room = call("project.inspect")["currentRoom"]
        assert call("scene.objects")["objects"][0]["id"] == placed
        first_edit("project.create_level", name="Next")
        assert not call("scene.objects")["objects"]
        first_edit("project.open_level", room=first_room)
        assert call("scene.objects")["objects"][0]["id"] == placed
        first_edit("scene.new")
        assert (
            call("project.inspect")["standalone"]
            and not call("scene.objects")["objects"]
        )
        print(
            "Blank startup, live Explorer, project creation, independent levels and File New passed",
            flush=True,
        )

        def king(operation, bad=False, **args):
            return call("adventure.king", bad, operation=operation, **args)

        dialogue = king("inspect")["dialogue"]
        assert len(dialogue) >= 100
        first = dialogue[0]
        edit = dict(id=first["id"], text=first["text"].replace("Pip!", "Pip Wickle!"))
        king("apply", True, **edit)
        king("preview", True, id=0, text="Unknown target")
        assert not king("preview", **edit)["applied"]
        assert king("inspect")["dialogue"][0] == first
        king("apply", confirm=True, **edit)
        assert "Pip Wickle!" in king("play", keys=["enter"])["view"][5]
        king("save", confirm=True, path="king-lines.json")
        king("undo", confirm=True)
        assert king("inspect")["dialogue"][0] == first
        king("open", confirm=True, path="king-lines.json")
        assert king("inspect")["dialogue"][0]["text"] == edit["text"]
        king("undo", confirm=True)
        tools = rpc("tools/list")["tools"]
        assert len({t["name"] for t in tools}) == len(tools)
        assert not any(t["name"] == "studio.command" for t in tools)
        print(len(tools), "tools", flush=True)
        coverage = call("studio.coverage")
        assert not coverage["unreviewed"], coverage["unreviewed"]
        assert not coverage["gaps"], coverage["gaps"]
        for operation in coverage["operations"]:
            assert "limit" not in operation or operation["id"] not in {
                "graph.draft",
                "midi.live",
                "workspace.recover",
            }
        layout = call("studio.layout")
        mesh_layout = call("studio.layout", workspace="mesh")
        assert (
            "Extrude" in mesh_layout["commands"] and "Inset" in mesh_layout["commands"]
        )
        pin_mesh = dict(
            workspace="mesh", operation="ribbon", ribbon={"pins": ["Extrude"]}
        )
        assert call("studio.layout", **pin_mesh, preview=True)["ribbon"]["pins"] == [
            "Extrude"
        ]
        assert call("studio.layout", workspace="mesh") == mesh_layout
        generator_layout = call("studio.layout", workspace="generator")
        assert (
            "Generate Batch" in generator_layout["commands"]
            and "Place in Scene" in generator_layout["commands"]
        )
        pin_generator = dict(
            workspace="generator",
            operation="ribbon",
            ribbon={"pins": ["Generate Batch"]},
        )
        assert call("studio.layout", **pin_generator, preview=True)["ribbon"][
            "pins"
        ] == ["Generate Batch"]
        assert call("studio.layout", workspace="generator") == generator_layout
        call("studio.layout", **pin_generator, confirm=True)
        assert call("studio.layout", workspace="generator")["ribbon"]["pins"] == [
            "Generate Batch"
        ]
        sprite_layout = call("studio.layout", workspace="sprite")
        assert (
            "0/Preview" in sprite_layout["groups"]
            and "Onion skin" in sprite_layout["commands"]
        )
        pin = dict(
            workspace="sprite", operation="ribbon", ribbon={"pins": ["Onion skin"]}
        )
        assert call("studio.layout", preview=True, **pin)["ribbon"]["pins"] == [
            "Onion skin"
        ]
        assert call("studio.layout", workspace="sprite") == sprite_layout
        call("studio.layout", True, **pin)
        call("studio.layout", True, **dict(pin, preview=True, ribbon={"pins": ["bad"]}))
        call("studio.layout", confirm=True, **pin)
        assert call("studio.layout", workspace="sprite")["ribbon"]["pins"] == [
            "Onion skin"
        ]
        assert call("studio.layout")["ribbon"] == layout["ribbon"]
        assert (
            "4/Audio" in layout["groups"] and "Gameplay › MIDI…" in layout["commands"]
        )
        assert "Gameplay › Cutscene Editor" in layout["commands"]
        changes = dict(
            mode=1,
            pins=["Gameplay › MIDI…"],
            hidden=["4/Interface"],
            order=["4/Audio", "4/Logic"],
        )

        def ribbon(settings, error=False, **options):
            return call(
                "studio.layout", error, operation="ribbon", ribbon=settings, **options
            )

        ribbon(changes, True)
        for bad in [
            dict(mode=3),
            dict(pins=["unknown"]),
            dict(hidden=["4/Missing"]),
            dict(order=["4/Audio", "4/Audio"]),
            dict(pins="bad"),
            dict(other=True),
        ]:
            ribbon(bad, True, confirm=True)
        assert ribbon(changes, preview=True)["ribbon"] == changes
        assert call("studio.layout")["ribbon"] == layout["ribbon"]
        assert ribbon(changes, confirm=True)["ribbon"] == changes
        assert call("studio.layout")["ribbon"] == changes
        assert ribbon(layout["ribbon"], confirm=True)["ribbon"] == layout["ribbon"]
        welcome = call("studio.welcome")
        assert not call("studio.welcome", showOnStartup=False, preview=True)[
            "showOnStartup"
        ]
        assert call("studio.welcome") == welcome
        call("studio.welcome", True, showOnStartup=False)
        assert not call("studio.welcome", showOnStartup=False, confirm=True)[
            "showOnStartup"
        ]
        call("studio.welcome", showOnStartup=welcome["showOnStartup"], confirm=True)
        assert len(call("studio.walkthrough")["steps"]) == 6
        call("studio.walkthrough", True, step=0)
        assert call("studio.log", lines=1)["lines"]
        call("studio.log", True, lines=501)
        call("studio.log", True, openFolder=True, confirm=True)
        assert coverage["version"] == 2
        for key in ("unknownTools", "unmappedTools", "stale"):
            assert not coverage[key], (key, coverage[key])
        assert coverage["mapped"] + len(coverage["unavailable"]) == len(
            coverage["commands"]
        )
        discovered = {t["name"] for t in tools}
        entries = coverage["commands"] + coverage["operations"]
        assert len({item["id"] for item in entries}) == len(entries)
        assert sum(w["total"] for w in coverage["workspaces"].values()) == len(entries)
        assert not any(w.get("missing") for w in coverage["workspaces"].values())
        assert {o["id"] for o in coverage["operations"]} >= {
            "graph.draft",
            "workspace.recover",
            "midi.live",
            "play.debug",
            "play.capture",
            "audio.clip",
            "build.delivery",
        }
        assert {t for item in entries for t in item["tools"]} == discovered
        assert sum(w.get("partial", 0) for w in coverage["workspaces"].values()) == sum(
            "limit" in i for i in entries
        )
        assert all(
            item.get("limit") or item.get("test") for item in coverage["operations"]
        )
        commands = call("studio.commands")["commands"]
        sprite_action = next(
            c for c in commands if c["commandId"] == "file.sprite-animator"
        )
        assert (
            sprite_action["shortcuts"] == "Ctrl+Shift+A" and sprite_action["editable"]
        )
        call(
            "studio.commands",
            True,
            commandId="file.sprite-animator",
            shortcut="Ctrl+S",
            preview=True,
        )
        assert {c["commandId"] for c in commands} == {
            c["id"] for c in coverage["commands"]
        }
        print(
            "Palette mappings", coverage["mapped"], "gaps", coverage["gaps"], flush=True
        )
        node_code(folder)
        shutil.copy(root / "examples/Switchyard.picoscene", folder)
        call("scene.open", path="Switchyard.picoscene")
        call("play.start")
        for result in (call("play.inspect"), call("play.pause")):
            assert "Prop #10 · patrol" in result["report"], result["report"]
            assert result["active"] < result["placed"]
        call("play.stop")
        # Prop behavior reuse: both signal names share their first 19 characters.
        assert call("studio.status", includeDrafts=True)["drafts"] == {}
        trial = json.loads((root / "examples/Timed Gate.picoscene").read_text())
        source, partner, target = [o["objectId"] for o in trial["objects"][2:5]]
        names = ["callbackWithPrefix1A", "callbackWithPrefix1B"]
        trial["rules"] = [
            *[
                ["collision:" + source + "|" + partner, "always", "", "emit", name]
                for name in names
            ],
            *[
                ["signal:" + name, "always", "", "add", "reward=" + str(n)]
                for n, name in enumerate(names, 1)
            ],
            ["contact:" + source, "always", "", "after", "alarm=500"],
            ["timer:alarm", "always", "", "call", "bonus"],
            ["function:bonus", "always", "", "add", "bonus=1"],
        ]
        (folder / "reuse.picoscene").write_text(json.dumps(trial))
        call("scene.open", path="reuse.picoscene")

        def reuse(tool, **args):
            return call(tool, revision=call("studio.status")["revision"], **args)

        snap = call("graph.list")
        reuse(
            "graph.update_node", nodeId=snap["nodes"][2]["nodeId"], note="Reward signal"
        )
        assembly = reuse("object.behavior", id=source)["assembly"]
        before = call("graph.list")
        call(
            "object.behavior",
            True,
            revision=before["revision"],
            id=partner,
            assembly=assembly,
            preview=True,
        )
        proposal = reuse("object.behavior", id=target, assembly=assembly, preview=True)[
            "changes"
        ]
        assert call("graph.list") == before
        assert proposal["retained"] == trial["rules"] and not proposal["removed"]
        for _ in range(10):
            changed = reuse(
                "object.behavior", id=target, assembly=assembly, confirm=True
            )["changes"]
            assert changed["added"] == proposal["added"]
        assert changed["removed"] == proposal["added"]
        result = call("graph.list")
        assert (
            len(result["rules"]) == 14
            and len({r[4] for r in result["rules"] if r[3] == "emit"}) == 4
        )
        assert sum(n.get("note") == "Reward signal" for n in result["nodes"]) == 2
        call("scene.select", id=source, also=[partner])
        call(
            "scene.remove",
            True,
            revision=call("studio.status")["revision"],
            preview=True,
        )
        proposed = reuse("scene.duplicate", preview=True)
        # Both selected props' edges move with them. The third prop still
        # refers to the copied partner through two additional signal branches.
        assert len(proposed["added"]) == 11 and len(proposed["ids"]) == 2, proposed
        assert (
            sum(
                r[0] == "collision:" + target + "|" + proposed["ids"][partner]
                for r in proposed["added"]
            )
            == 2
        )
        assert call("graph.list")["nodes"] == result["nodes"]
        reuse("scene.duplicate")
        assert len(call("graph.list")["rules"]) == 25
        reuse("studio.undo")
        assert call("graph.list")["nodes"] == result["nodes"]
        reuse("scene.save", overwrite=True)
        reuse("scene.new")
        call("scene.open", path="reuse.picoscene")
        assert call("graph.list")["nodes"] == result["nodes"]
        print(
            "Collision copies, callback isolation, notes, preview, Undo and reopen passed",
            flush=True,
        )
        call("scene.open", True, path="../outside.picoscene")
        call("scene.open", path="Gem Audio.picoscene")
        info = call("graph.list")
        index = next(node["index"] for node in info["nodes"] if node["op"] == "sound")
        sound_id = info["nodes"][index]["nodeId"]
        assert len({n["nodeId"] for n in info["nodes"]}) == len(info["nodes"])
        tracks = call("graph.presets", nodeId=sound_id)
        assert tracks["type"] == "Sound FX" and tracks["current"].startswith("Crystal|")
        wires = tracks["wires"]
        parent = info["nodes"][index]["inputId"]
        assert parent in wires["inputSources"] and not wires["outputTargets"]
        assert (
            sound_id in call("graph.presets", nodeId=parent)["wires"]["outputTargets"]
        )
        assert (
            "sound" in wires["linkedActions"] and "music" not in wires["linkedActions"]
        )
        linked_step = dict(
            nodeId=sound_id, revision=info["revision"], shareValue=True, op="sound"
        )
        call("graph.add_step", True, **dict(linked_step, op="music"))
        call("graph.add_step", True, **linked_step, value="override")
        draft = call("graph.add_step", preview=True, **linked_step)
        assert call("graph.list")["nodes"] == info["nodes"]
        applied = call("graph.add_step", **linked_step)
        for plan in [draft, dict(call("graph.list"), index=applied["index"])]:
            extra = plan["nodes"][plan["index"]]
            assert extra["inputId"] == parent and extra["value"] == tracks["current"]
            assert (
                extra["sharedValue"]
                and extra["sharedValue"] == plan["nodes"][index]["sharedValue"]
            )
        assert (
            extra["nodeId"]
            in call("graph.presets", nodeId=sound_id)["wires"]["valueTargets"]
        )
        call("studio.undo", revision=call("studio.status")["revision"])
        assert call("graph.list")["nodes"] == info["nodes"]
        info = call("graph.list")
        names = {v["label"]: v["value"] for v in tracks["choices"]}
        assert "Firefly" not in names and names["Coin"].startswith("Coin|")
        selector = dict(nodeId=sound_id, revision=info["revision"], choice="Coin")
        call("graph.update_node", True, **dict(selector, choice="Firefly"))
        call("graph.update_node", True, **selector, value=names["Coin"])
        draft = call("graph.update_node", **selector, preview=True)
        assert draft["nodes"][index]["value"] == names["Coin"]
        assert call("graph.list")["nodes"] == info["nodes"]
        call("graph.update_node", **selector)
        assert call("graph.list")["nodes"] == draft["nodes"]
        call("studio.undo", revision=call("studio.status")["revision"])
        assert call("graph.list")["nodes"] == info["nodes"]
        info = call("graph.list")
        condition = info["nodes"][index]["input"]
        keep_steps = reuse("graph.remove", indices=[condition], preview=True)
        assert (
            keep_steps["rules"] == info["rules"]
            and len(keep_steps["nodes"]) == len(info["nodes"]) - 1
        )
        plan = reuse("graph.remove", nodeIds=[sound_id], preview=True)
        assert sound_id in plan["removedNodeIds"] and len(plan["removedNodeIds"]) == 3
        reuse("graph.remove", nodeIds=[sound_id])
        assert call("graph.list")["nodes"] == plan["nodes"]
        reuse("studio.undo")
        info = call("graph.list")
        params = dict(nodeId=sound_id, revision=info["revision"], stepMs=80)
        call("graph.update_node", True, **params, index=index - 1)
        call(
            "graph.update_node",
            True,
            revision=info["revision"],
            nodeId="missing",
            stepMs=80,
        )
        duplicate = [dict(n) for n in info["nodes"]]
        duplicate[0]["nodeId"] = sound_id
        call("graph.apply", True, revision=info["revision"], nodes=duplicate)
        call("graph.update_node", preview=True, **params)
        call("graph.update_node", **params)
        call("graph.update_node", True, **params)
        assert call("graph.check")["valid"]
        call("play.start")
        for key in ["Return", "Right", "Right", "Right"]:
            state = call("play.input", key=key)
        assert "Score 1" in state["report"] and state["effect"].startswith(
            "Crystal|80|"
        ), state
        assert (
            state["music"].startswith("Firefly|125|")
            and state["musicSerial"] == state["effectSerial"] == 1
        )
        labels = {item["index"]: item["label"] for item in state["liveValues"]}
        assert (
            labels[index] == f'{state["effectRemainingMs"]} ms left'
            and "Looping" in labels.values()
        )
        call("play.set_counter", True, name="bonus", value=7)
        call("play.pause")
        paused = call("play.set_counter", name="bonus", value=7)
        assert "bonus = 7" in paused["report"], paused
        call("play.stop")
        call("studio.undo", revision=call("studio.status")["revision"])
        assert "Crystal|60|" in call("graph.list")["nodes"][index]["value"]
        call("studio.redo", revision=call("studio.status")["revision"])
        call("scene.copy", path="edited.picoscene")
        call("scene.copy", True, path="edited.picoscene")
        call("studio.undo", revision=call("studio.status")["revision"])
        call("scene.open", path="edited.picoscene")
        assert "Crystal|80|" in call("graph.list")["nodes"][index]["value"]
        print(
            "Gem Audio edit, stale revision, Play, Undo, Redo and reopen passed",
            flush=True,
        )

        def edit(command, **fields):
            return call(command, revision=call("studio.status")["revision"], **fields)

        # The editor returns canonical paths, so resolve the test path too.
        recent = call("studio.welcome")["recent"]
        assert (folder / "edited.picoscene").resolve() in [
            Path(p).resolve() for p in recent
        ], recent
        assert not call("studio.problems")["lastFailure"]
        call("studio.problems", True, dismissFailure="stale failure")
        assert edit("studio.repeat", confirm=True)["tool"] == "studio.problems"
        call("build.check")
        assert edit("studio.repeat", confirm=True)["result"]["bytes"] > 0
        for name in ("Guard Duty", "Gate Patrol"):
            shutil.copy(root / "examples" / (name + ".picoscene"), folder)
        call("scene.open", path="Guard Duty.picoscene")
        preset = next(
            p["key"]
            for p in call("graph.presets")["behaviors"]
            if p["name"] == "Contact enemy"
        )
        original = call("graph.list")["rules"]
        for target in [r[0].split(":")[1] for r in original[:2]]:
            inputs = dict(hp=5, damage=2, drop="Silver", signal="gone")
            opts = dict(id=target, preset=preset)
            rev = call("studio.status")["revision"]
            call(
                "object.behavior",
                True,
                revision=rev,
                **opts,
                inputs=dict(inputs, hp=0),
                preview=True,
            )
            preview = edit("object.behavior", **opts, inputs=inputs, preview=True)[
                "changes"
            ]
            assert call("studio.status")["revision"] == rev
            assert (
                edit("object.behavior", **opts, inputs=inputs, confirm=True)["changes"]
                == preview
            )
            assert preview["added"][0][4] == target + "|5,2,Silver,gone"
        edit("studio.undo")
        edit("studio.undo")
        assert call("graph.list")["rules"] == original
        call("scene.open", path="Gate Patrol.picoscene")
        before = call("tiles.inspect")["actors"]
        patch = dict(name="Scout", route=[[5, 1], [4, 2]], radius=3)
        for bad in [
            dict(route=[]),
            dict(route=[[3, 1]]),
            dict(radius=-1),
            dict(route=[[64, 0]]),
        ]:
            call(
                "tiles.actor",
                True,
                revision=call("studio.status")["revision"],
                operation="update",
                actor=dict(patch, **bad),
            )
        call(
            "tiles.edit",
            True,
            revision=call("studio.status")["revision"],
            width=6,
            preview=True,
        )
        proposed = edit("tiles.actor", operation="update", actor=patch, preview=True)[
            "actors"
        ]
        assert call("tiles.inspect")["actors"] == before
        assert (
            edit("tiles.actor", operation="update", actor=patch)["actors"] == proposed
        )
        edit("studio.undo")
        assert call("tiles.inspect")["actors"] == before
        edit("studio.redo")
        edit("scene.save", overwrite=True)
        call("scene.open", path="Gate Patrol.picoscene")
        assert call("tiles.inspect")["actors"] == proposed
        shutil.copy(root / "examples/Gem Patrol.picoscene", folder)
        call("scene.open", path="Gem Patrol.picoscene")
        patrol = call("tiles.inspect")
        assert [a["name"] for a in patrol["actors"]] == ["Scout", "Guide", "Guard"]
        rev = patrol["revision"]
        actor = dict(name="Patrol", x=10, y=1, behavior="vertical", damage=5)
        for override in [
            dict(x=5),
            dict(x=1),
            dict(y=0),
            dict(name="Scout"),
            dict(pixels="0" * 64),
            dict(pace=17),
            dict(damage=-1),
            dict(behavior="unknown"),
        ]:
            call(
                "tiles.actor",
                True,
                revision=rev,
                operation="add",
                actor=dict(actor, **override),
            )
        for layer, mark in [("Gameplay", "#"), ("Collision", "#"), ("Gameplay", "P")]:
            call(
                "tiles.edit",
                True,
                revision=rev,
                strokes=[dict(layer=layer, mark=mark, x=5, y=1)],
            )
        call("tiles.edit", True, revision=rev, width=6, confirmCrop=True)
        assert (
            len(
                edit("tiles.actor", operation="add", actor=actor, preview=True)[
                    "actors"
                ]
            )
            == 4
        )
        assert call("tiles.inspect") == patrol
        assert (
            edit("tiles.actor", operation="add", actor=actor)["actors"][3]["behavior"]
            == "vertical"
        )
        assert (
            edit("tiles.actor", operation="remove", actor=dict(name="Patrol"))["actors"]
            == patrol["actors"]
        )
        edit("studio.undo")
        edit("studio.undo")
        call("build.app", path="patrol.py")
        assert "_actor_step" in (folder / "patrol.py").read_text()
        call("play.start")
        initial = call("play.input", key="Return")["actors"]
        assert call("play.input", key="Up")["actors"] == initial
        assert call("play.input", key="Right")["actors"][2]["phase"] == 1
        contact = call("play.input", key="Right")
        assert [(a["x"], a["y"]) for a in contact["actors"]] == [(3, 1), (1, 3), (8, 8)]
        assert (
            contact["state"]["hp"] == 80 and contact["state"]["counters"]["hits"] == 1
        )
        call("play.stop")
        edit("tiles.actor", operation="update", actor=dict(name="Scout", damage=100))
        call("play.start")
        for key in ["Return", "Right", "Right"]:
            state = call("play.input", key=key)
        assert "Finished" in state["report"], state
        restarted = call("play.input", key="Return")
        assert restarted["state"]["hp"] == 100 and restarted["actors"] == initial
        call("play.stop")
        edit("studio.undo")
        slots = json.loads((folder / "Gem Patrol.picoscene").read_text())
        slots["tiles"]["rules"] = [
            ["enter:2,1,1,1", "always", "", "save", "patrol"],
            ["enter:1,2,1,1", "always", "", "load", "patrol"],
            ["enter:3,1,1,1", "always", "", "load", "patrol"],
        ]
        (folder / "Slots.picoscene").write_text(json.dumps(slots))
        call("scene.open", path="Slots.picoscene")
        call("play.start")
        call("play.input", key="Return")
        saved = call("play.input", key="Right")
        restored = call("play.input", key="Right")
        assert (
            saved["actors"][0]["x"] == 4 and restored["actors"] == saved["actors"]
        ), restored
        assert restored["state"]["hp"] == 100
        call("play.stop")

        def exported_id(name):
            call("build.app", path=name + ".py")
            return (
                (folder / (name + ".py"))
                .read_text()
                .split("\nSAVE_ID = '")[-1]
                .split("'")[0]
            )

        original_slot = exported_id("before")
        assert len(original_slot) == 64
        edit(
            "tiles.edit",
            objective="Find the exit",
            sprites=[dict(frame=1, pixels="1" * 64)],
        )
        assert exported_id("repainted") == original_slot
        call("play.start")
        call("play.input", key="Return")
        state = call("play.input", key="Down")
        assert "Game loaded" in state["report"] and state["actors"] == saved["actors"]
        call("play.stop")
        edit("tiles.edit", goal="rules")
        assert exported_id("different_goal") != original_slot
        edit("studio.undo")
        edit("studio.undo")
        print(
            "Actor editing, collision, contact, restart, saves and SD export passed",
            flush=True,
        )
        # A question on the only gem must settle before automatic completion.
        last = json.loads((folder / "Gem Audio.picoscene").read_text())
        last.pop("nodeLayout", None)
        last["tiles"].update(
            rows=["#####", "#P*.#", "#####"],
            sound=False,
            rules=[
                ["start", "always", "", "grant", "Key=2"],
                ["start", "always", "", "checkpoint", ""],
                ["pickup", "has", "Key", "consume", "Key=1"],
                ["pickup", "always", "", "ask", "end|Choose|Continue|Retry"],
                ["choice:end=2", "always", "", "respawn", ""],
                ["choice:end=1", "always", "", "ask", "confirm|Finish?|Yes|No"],
                ["choice:confirm=1", "always", "", "add", "answered=1"],
                ["choice:confirm=2", "always", "", "fail", "Declined"],
            ],
        )
        (folder / "Last Gem.picoscene").write_text(json.dumps(last))
        call("scene.open", path="Last Gem.picoscene")
        call("build.check")
        call("play.start")

        def press(key):
            return call("play.input", key=key)

        assert press("Return")["state"]["bag"] == {"Key": 2}
        press("Right")
        assert call("play.inspect")["state"]["bag"] == {"Key": 1}
        press("Down")
        restored = press("Return")
        assert (
            restored["state"]["bag"] == {"Key": 2} and "Score 0" in restored["report"]
        )
        press("Right")
        assert "Finish?" in press("Return")["report"]
        finished = press("Return")["report"]
        assert "Finished" in finished and "answered = 1" in finished, finished
        assert press("Left")["report"] == finished
        assert press("Return")["state"]["bag"] == {"Key": 2}
        press("Right")
        press("Return")
        press("Down")
        declined = press("Return")["report"]
        assert "Finished" in declined and "fail Declined" in declined, declined
        call("play.stop")
        print(
            "Final pickup dialogue, inventory, respawn and explicit ending passed",
            flush=True,
        )
        for event in ("step", "pickup", "enter:2,1,1,1"):
            last["tiles"].update(
                goal="rules",
                rules=[
                    [event, "always", "", "ask", "first|Ready?|Yes|No"],
                    ["choice:first=1", "always", "", "ask", "next|Continue?|Yes|No"],
                    ["choice:next=1", "always", "", "give", "Pass"],
                    ["enter:2,1,2,1", "has", "Pass", "finish", "Through the gate"],
                ],
            )
            (folder / "Question.picoscene").write_text(json.dumps(last))
            call("scene.open", path="Question.picoscene")
            call("play.start")
            press("Return")
            assert "Ready?" in press("Right")["report"]
            assert "Continue?" in press("Return")["report"]
            result = press("Return")["report"]
            assert (
                "Finished" in result
                and "Score 1" in result
                and "Through the gate" in result
            ), result
            call("play.stop")
        last["tiles"].update(rules=[["start", "always", "", "message", "Explore"]])
        (folder / "Endless.picoscene").write_text(json.dumps(last))
        call("scene.open", path="Endless.picoscene")
        assert "End game" in call("tiles.inspect")["goalWarning"]
        assert call("studio.problems")["issues"][0]["warning"]
        call("build.check")
        call("play.start")
        press("Return")
        assert "Playing" in press("Right")["report"]
        call("play.stop")
        # A broken alternative should not disable the exit that still works.
        last["tiles"]["rules"] = [
            ["enter:0,1,1,1", "always", "", "finish", "Wall"],
            ["enter:2,1,1,1", "always", "", "finish", "Open"],
        ]
        (folder / "Alternative.picoscene").write_text(json.dumps(last))
        call("scene.open", path="Alternative.picoscene")
        alternative = call("tiles.inspect")
        assert (
            not alternative["playError"] and "unreachable" in alternative["goalWarning"]
        )
        call("build.check")
        call("play.start")
        press("Return")
        assert "finish Open" in press("Right")["report"]
        call("play.stop")
        shutil.copy(root / "examples/Exit Run.picoscene", folder)
        call("scene.open", path="Exit Run.picoscene")
        goal = call("tiles.inspect")
        assert goal["goal"] == "rules" and not goal["gems"] and not goal["playError"]
        assert goal["goalText"] == "Take the key to the gate"
        for bad in [
            dict(goal="auto"),
            dict(objective="x" * 29),
            dict(objective="a\nb"),
        ]:
            call("tiles.edit", True, revision=goal["revision"], **bad)
        assert (
            "at least one Gem"
            in edit("tiles.edit", goal="collectAll", preview=True)["playError"]
        )
        assert call("tiles.inspect") == goal
        edit("tiles.edit", goal="collectAll")
        for operation in ("play.start", "build.check"):
            assert "at least one Gem" in call(operation, True)["error"]
        edit("studio.undo")
        gem = dict(layer="Gameplay", mark="*", x=2, y=1)
        blocked = dict(layer="Collision", mark="#", x=2, y=7)
        bonus = [dict(gem, y=7), blocked]
        assert (
            "unreachable"
            in edit("tiles.edit", goal="collectAll", strokes=bonus, preview=True)[
                "playError"
            ]
        )
        assert not edit("tiles.edit", strokes=bonus, preview=True)["playError"]
        for change in (
            dict(width=10, confirmCrop=True),
            dict(strokes=[dict(blocked, x=10, y=1)]),
            dict(strokes=[dict(blocked, y=1)]),
        ):
            preview = edit("tiles.edit", preview=True, **change)
            assert (
                "unreachable" in preview["playError"]
                and not call("tiles.inspect")["playError"]
            )
            edit("tiles.edit", **change)
            assert not call("studio.problems")["issues"][0]["warning"]
            for operation in ("play.start", "build.check"):
                assert "unreachable" in call(operation, True)["error"]
            edit("studio.undo")
        blocked.update(x=1, y=1)
        assert (
            "Player start"
            in edit("tiles.edit", strokes=[blocked], preview=True)["playError"]
        )
        assert (
            edit("tiles.edit", goal="collectAll", strokes=[gem])["goalText"]
            == "Collect every gem"
        )
        call("play.start")
        press("Return")
        assert "Finished" in press("Right")["report"]
        call("play.stop")
        edit("studio.undo")
        assert call("tiles.inspect")["map"] == goal["map"]
        edit("tiles.edit", objective="Unlock the gate", strokes=[gem])
        edit("scene.save", overwrite=True)
        call("scene.open", path="Exit Run.picoscene")
        assert call("tiles.inspect")["goalText"] == "Unlock the gate"
        call("build.check")
        call("play.start")
        press("Return")
        first = press("Right")
        assert "Playing" in first["report"] and "Score 1" in first["report"]
        for key in ["Right", "Down", "Down", "Up", "Up"] + ["Right"] * 7:
            result = press(key)
        assert "Gate unlocked" in result["report"] and "Finished" in result["report"]
        call("play.stop")
        call("scene.open", path="edited.picoscene")
        original = call("tiles.inspect")
        assert original["goal"] == "collectAll"
        exitKey = next(
            p["key"]
            for p in call("graph.presets")["presets"]
            if p["name"] == "Reach exit"
        )
        edit("graph.insert_preset", key=exitKey)
        assert ["enter:2,1,1,1", "always", "", "finish", "Exit reached"] in call(
            "graph.list"
        )["rules"]
        edit("studio.undo")
        original = call("tiles.inspect")
        assert (
            original["start"] == [1, 1]
            and original["gems"] == 4
            and len(original["sprites"]) == 18
        )
        tile_recipe = next(
            g["recipe"]
            for g in call("asset.generators")["generators"]
            if g["kind"] == "Lantern"
        )
        generated = [dict(frame=11, recipe=tile_recipe)]
        proposed = edit("tiles.edit", sprites=generated, preview=True)
        assert call("tiles.inspect")["sprites"] == original["sprites"]
        assert len(set(proposed["sprites"][11]["pixels"])) > 1
        assert edit("tiles.edit", sprites=generated)["sprites"] == proposed["sprites"]
        edit("studio.undo")
        assert call("tiles.inspect")["sprites"] == original["sprites"]
        original = call("tiles.inspect")
        call(
            "tiles.edit",
            True,
            revision=call("studio.status")["revision"],
            sprites=[dict(frame=11, recipe={}, pixels="0" * 64)],
        )
        stroke = [
            dict(action="clear"),
            dict(action="rect", x=1, y=1, x2=6, y2=6, filled=True, color="#edb44e"),
        ]
        draft = dict(source=dict(width=8, height=8), edits=stroke, path="frames.png")
        rendered = call("sprite.compose", preview=True, **draft)
        assert not (Path(work) / "frames.png").exists()
        call("sprite.compose", True, **draft)
        saved = call("sprite.compose", confirm=True, **draft)
        assert Path(saved["path"]).read_bytes() == base64.b64decode(rendered["sheet"])
        call("sprite.compose", True, confirm=True, **draft)
        changed = edit(
            "tiles.edit", preview=True, sprites=[dict(frame=2, edits=stroke)]
        )
        assert changed["sprites"][2]["pixels"] == "0" * 8 + "02222220" * 6 + "0" * 8
        call(
            "tiles.edit",
            True,
            revision=original["revision"],
            sprites=[dict(frame=2, edits=[{"action": "duplicate"}])],
        )
        assert original == call("tiles.inspect")
        stages = [
            dict(layer="Gameplay", mark="P", x=2, y=1),
            dict(layer="Gameplay", mark="*", x=1, y=1),
            dict(layer="Background", mark="2", x=0, y=1, width=3),
            dict(layer="Foreground", mark="7", x=4, y=1),
            dict(layer="Collision", mark="#", x=2, y=1),
        ]
        tiles = dict(
            title="Trail",
            sound=False,
            width=14,
            height=11,
            strokes=stages,
            sprites=[
                dict(frame=0, pixels="1" * 64),
                dict(frame=2, pixels="2" * 64),
                dict(frame=17, pixels="4567" * 16),
            ],
        )
        test = edit("tiles.edit", preview=True, **tiles)
        assert (
            test["start"] == [2, 1]
            and test["gems"] == 5
            and "collision" in test["playError"]
        )
        assert (
            test["map"]["layer0"][1][:3] == "222" and test["map"]["layer1"][1][4] == "7"
        )
        rev = original["revision"]
        call(
            "tiles.edit",
            True,
            revision=rev,
            strokes=stages + [dict(layer="Gameplay", mark="#", x=-1, y=1)],
        )
        call("tiles.edit", True, revision=rev, sprites=[dict(frame=0, pixels="8" * 64)])
        call("tiles.edit", True, revision=rev, width=9)
        assert call("tiles.inspect") == original
        stages[-1]["x"] = 0
        applied = edit("tiles.edit", **tiles)
        assert not applied["playError"] and applied["revision"] != rev
        call("studio.quit", True, revision=applied["revision"], confirm=True)
        call("tiles.edit", True, revision=rev, **tiles)
        assert edit("tiles.edit", width=13, confirmCrop=True)["crop"]
        edit("studio.undo")
        call("scene.copy", path="painted.picoscene")
        edit("studio.undo")
        assert call("tiles.inspect")["map"] == original["map"]
        call("scene.open", path="painted.picoscene")
        assert call("tiles.inspect")["sprites"] == applied["sprites"]
        assert call("tiles.inspect")["map"] == applied["map"]
        call("scene.open", path="edited.picoscene")
        assert call("studio.panels", panel="designer", open=True)["panels"]["designer"]
        old_layers = call("hud.inspect")["layers"]
        wind = dict(type="wind", label="Gust", content="right", x=224, y=161)
        assert edit("hud.edit", layers=[wind], preview=True)["layers"][-1]["type"] == "wind"
        assert call("hud.inspect")["layers"] == old_layers
        for invalid in [dict(wind, content="down"), dict(wind, x=225)]:
            call("hud.edit", True, revision=call("studio.status")["revision"], layers=[invalid])
        added = edit("hud.edit", layers=[wind])["layers"][-1]
        edit("hud.edit", layers=[dict(nodeId=added["nodeId"], content="up")])
        assert call("hud.inspect")["layers"][-1]["content"] == "up"
        edit("studio.undo")
        assert call("hud.inspect")["layers"][-1] == added
        edit("studio.undo")
        assert call("hud.inspect")["layers"] == old_layers
        caption = dict(type="text", label="Goal", content="Four gems", x=8, y=28)
        created = edit("hud.edit", layers=[caption], preview=True)
        assert (
            created["layers"][-1]["content"] == "Four gems"
            and call("hud.inspect")["layers"] == old_layers
        )
        call(
            "hud.edit",
            True,
            revision=created["revision"],
            layers=[caption, dict(caption, x=400)],
        )
        call(
            "hud.edit",
            True,
            revision=created["revision"],
            layers=[dict(kind="panel", type="menu", title="Paused")],
        )
        layer = edit("hud.edit", layers=[caption])["layers"][-1]
        remove_layer = dict(nodeId=layer["nodeId"], remove=True)
        assert (
            edit("hud.edit", layers=[remove_layer], preview=True)["layers"]
            == old_layers
        )
        assert edit("hud.edit", layers=[remove_layer])["layers"] == old_layers
        call(
            "hud.edit",
            True,
            revision=call("studio.status")["revision"],
            layers=[remove_layer],
        )
        edit("studio.undo")
        edit("hud.edit", layers=[dict(nodeId=layer["nodeId"], x=16)])
        call("play.start")
        assert (
            call("play.input", key="Return")["state"]["hud"]["Goal"]
            == "Goal|text|Four gems|16|28"
        )
        call("play.stop")
        edit("studio.undo")
        assert call("hud.inspect")["layers"][-1] == layer
        edit("studio.undo")
        assert call("hud.inspect")["layers"] == old_layers
        assert not call("studio.panels", panel="designer", open=False)["panels"][
            "designer"
        ]
        print(
            "Welcome, diagnostics, repeat, tile batches, sprites and HUD playback passed",
            flush=True,
        )
        base = call("graph.list")
        assert base["nodes"][index]["nodeId"] == sound_id
        presets = {p["name"]: p for p in call("graph.presets")["presets"]}
        assert presets["Crystal"]["family"] == "Sound FX"
        assert base["nodes"][index]["executionFrom"] == ["trigger", "condition"]
        assert base["nodes"][index]["editor"] == "Open Audio Studio"
        coin = dict(family="Sound FX", clip=presets["Coin"]["clip"])
        call(
            "graph.place_clip",
            True,
            revision=base["revision"],
            index=next(n["index"] for n in base["nodes"] if n["op"] == "music"),
            **coin,
        )
        preview = edit("graph.place_clip", preview=True, index=index, **coin)
        assert preview["nodes"][index]["value"] == coin["clip"] and base == call(
            "graph.list"
        )
        edit("graph.place_clip", index=index, **coin)
        edit("studio.undo")
        assert call("graph.list")["nodes"] == base["nodes"]
        before_duplicate = call("graph.list")
        duplicate = edit("graph.duplicate", nodeIds=[sound_id], preview=True)
        assert duplicate["nodes"][-1]["nodeId"] != sound_id
        assert duplicate["nodes"][-1]["inputId"] == base["nodes"][index]["inputId"]
        assert call("graph.list") == before_duplicate
        edit("graph.duplicate", indices=[index])
        assert len(call("graph.list")["nodes"]) == len(base["nodes"]) + 1
        edit("studio.undo")
        assert call("graph.list")["nodes"] == base["nodes"]
        call(
            "graph.duplicate",
            True,
            nodeIds=["unknown"],
            revision=call("studio.status")["revision"],
        )
        start = len(base["nodes"])
        branch = [
            dict(type="trigger", op="pickup", x=0, y=350),
            dict(type="condition", op="score", value="1", input=start, x=222, y=350),
            dict(
                type="action", op="add", value="passed=1", input=start + 1, x=444, y=350
            ),
            dict(
                type="else", op="add", value="missed=1", input=start + 1, x=444, y=460
            ),
        ]
        edit("graph.append", nodes=branch)
        delayed = edit(
            "graph.add_step",
            index=start + 3,
            op="message",
            value="Try again",
            delayMs=250,
            preview=True,
        )
        assert any(
            n["op"] == "after" and n["owner"] == "onFalse" for n in delayed["nodes"]
        )
        assert (
            delayed["nodes"][-2]["op"] == "timer"
            and call("graph.list")["nodes"][-1]["type"] == "else"
        )
        split = edit("graph.split_branches", index=start + 1)
        assert split["onTrue"] == "onTrue" and split["onFalse"] == "onFalse"
        edit("graph.rename", current="onTrue", name="firstGem")
        nodes = call("graph.list")["nodes"]
        assert nodes[start + 2]["value"] == "firstGem"
        entry = next(
            n["index"]
            for n in nodes
            if n["op"] == "function" and n["value"] == "firstGem"
        )
        added = edit("graph.place_clip", index=entry, **coin)["index"]
        added_id = call("graph.list")["nodes"][added]["nodeId"]
        moved = edit("graph.reorder", nodeId=added_id, direction="earlier")["index"]
        assert call("graph.list")["nodes"][moved]["nodeId"] == added_id
        assert call("graph.list")["nodes"][moved]["value"] == coin["clip"]
        edit("graph.extract", nodeIds=[added_id], name="ring")
        assert any(
            n["owner"] == "ring" and n["nodeId"] == added_id
            for n in call("graph.list")["nodes"]
        )
        call("play.start")
        for key in ["Return", "Right", "Right", "Right"]:
            state = call("play.input", key=key)
        assert (
            "passed = 1" in state["report"] and state["effect"] == coin["clip"]
        ), state
        call("play.stop")
        for _ in range(2):
            edit("graph.insert_preset", key=presets["Signal or timeout"]["key"])
        timers = {
            n["index"]: n["value"]
            for n in call("graph.list")["nodes"]
            if n["op"] == "timer"
        }
        assert set(timers.values()) == {"delay", "delay_2"}
        call("play.start")
        for key in ["Return", "Right", "Right", "Right"]:
            state = call("play.input", key=key)
        labels = {item["index"]: item["label"] for item in state["liveValues"]}
        for node, timer in timers.items():
            remaining, interval = state["state"]["timers"][timer]
            assert 0 < remaining <= 3000 and interval == 0
            assert labels[node] == f"{remaining} ms left"
        call("play.stop")
        assert call("build.check")["bytes"] > 0
        edit(
            "graph.remove", indices=list(range(start, len(call("graph.list")["nodes"])))
        )
        assert call("graph.list")["rules"] == base["rules"]
        edit("scene.save", overwrite=True)
        print(
            "Graph ports, presets, branches, extraction, clip drops, Play and Undo passed",
            flush=True,
        )
        edit("graph.insert_preset", key=presets["Audio reward"]["key"])
        reward = next(
            n
            for n in call("graph.list")["nodes"]
            if n["op"] == "call" and n["value"].startswith("rewardAudio|")
        )
        assert (
            reward["parameters"] == {"theme": "music", "jingle": "fx"}
            and reward["arguments"]["jingle"] == coin
        )
        target_id = reward["nodeId"]
        call(
            "graph.route_result",
            True,
            nodeId=target_id,
            success="same",
            denied="same",
            revision=call("studio.status")["revision"],
        )
        routes = dict(nodeId=target_id, success="Granted", denied="Locked")
        preview = edit("graph.route_result", preview=True, **routes)
        assert preview["success"] == "Granted" and preview["denied"] == "Locked"
        assert call("graph.list")["nodes"][reward["index"]] == reward
        routed = edit("graph.route_result", **routes)
        nodes = call("graph.list")["nodes"]
        assert nodes[reward["index"]]["value"] == routed["wrapper"]
        assert (
            next(n for n in nodes if n["nodeId"] == target_id)["arguments"]
            == reward["arguments"]
        )
        for message, count in [("Success", 1), ("Denied", 2)]:
            m = next(n for n in nodes if n["op"] == "message" and n["value"] == message)
            edit(
                "graph.update_node",
                nodeId=m["nodeId"],
                op="add",
                value="outcome=" + str(count),
            )
        for expected in [1, 2]:
            if expected == 2:
                ret = next(n for n in nodes if n["op"] == "return")
                edit("graph.update_node", nodeId=ret["nodeId"], value="0")
            call("play.start")
            for key in ["Return", "Right", "Right", "Right"]:
                state = call("play.input", key=key)
            assert state["state"]["counters"]["outcome"] == expected
            call("play.stop")
            # Run these exact compiled rules in the SD player without a board or speakers.
            player = dict(
                ticks_ms=lambda: 0,
                ticks_add=lambda a, b: a + b,
                ticks_diff=lambda a, b: a - b,
                _ending="",
                _message="",
                _room="test",
            )
            exec((root / "scene/gameplay.py").read_text(), player)
            assert player["_rules"](
                None, "pickup", call("graph.list")["rules"], 1, set()
            )
            assert player["_counters"]["outcome"] == expected
            assert player["_tracks"]["sound"][1] == [784, 1047]
        assert call("build.check")["bytes"] > 0
        for _ in range(4):
            edit("studio.undo")
        assert call("graph.list")["nodes"][reward["index"]] == reward
        print(
            "Named call outcomes, both playback paths, build and Undo passed",
            flush=True,
        )
        entry_id = next(
            n["nodeId"] for n in call("graph.list")["nodes"] if n["op"] == "function"
        )
        parameters = [dict(name="theme", type="music"), dict(name="jingle", type="fx")]
        changed = edit(
            "graph.set_parameters",
            nodeId=entry_id,
            parameters=parameters,
            returnType="int",
            preview=True,
        )
        assert all(
            n["returnType"] == "int" for n in changed["nodes"] if n["op"] == "function"
        )
        call(
            "graph.set_parameters",
            True,
            revision=call("studio.status")["revision"],
            nodeId=entry_id,
            parameters=parameters[::-1],
        )
        call(
            "graph.remove",
            True,
            revision=call("studio.status")["revision"],
            nodeIds=["unknown"],
        )
        call(
            "graph.set_arguments",
            True,
            revision=call("studio.status")["revision"],
            nodeId=target_id,
            arguments={"theme": coin},
        )
        change = dict(
            nodeId=target_id,
            arguments={
                "jingle": {"family": "Sound FX", "clip": presets["Jump"]["clip"]}
            },
        )
        preview = edit("graph.set_arguments", preview=True, **change)
        assert (
            preview["nodes"][reward["index"]]["arguments"]["jingle"]
            == change["arguments"]["jingle"]
        )
        assert call("graph.list")["nodes"][reward["index"]] == reward
        edit("graph.set_arguments", **change)
        call("play.start")
        for key in ["Return", "Right", "Right", "Right"]:
            state = call("play.input", key=key)
        assert state["effect"] == presets["Jump"]["clip"] and state["music"].startswith(
            "Loop|125|"
        ), state
        assert state["state"]["counters"]["local.played"] == 1
        call("play.stop")
        edit("studio.undo")
        assert call("graph.list")["nodes"][reward["index"]] == reward
        edit("studio.undo")
        print(
            "Node IDs, typed Music and FX arguments, preview and Undo passed",
            flush=True,
        )

        clip = "Notes|125|262,0,330,392"
        song = call("midi.from_clip", clip=clip)["song"]
        lane = dict(song=song, track=0, channel=0, controller=11)
        values = {"from": 0, "to": 100}
        curve = call(
            "midi.lane",
            **lane,
            operation="ramp",
            start=0,
            end=250,
            spacing=100,
            **values,
        )
        assert curve["points"] == [[0, 0], [100, 40], [200, 80], [250, 100]]
        smooth = call(
            "midi.lane",
            **lane,
            operation="ramp",
            smooth=True,
            start=0,
            end=250,
            spacing=100,
            **values,
        )
        assert smooth["points"] == [[0, 0], [100, 35], [200, 90], [250, 100]]
        drums = dict(track=0, channel=9, start=0, grid=125)
        kit = call("midi.notes", song=song, **drums, hits=[[36, 0, 95], [42, 1, 77]])
        assert [n["key"] for n in kit["notes"] if n["channel"] == 9] == [36, 42]
        changed = call(
            "midi.notes",
            song=kit["song"],
            **drums,
            end=250,
            strength=50,
            swing=40,
            velocity=65,
        )
        assert [n["start"] for n in changed["notes"] if n["channel"] == 9] == [0, 150]
        assert [150, "992a41"] in changed["song"]["tracks"][0]
        removed = call(
            "midi.notes", song=kit["song"], **drums, hits=[[36, 0, 0], [42, 1, 0]]
        )
        assert removed["song"] == song
        call("midi.notes", True, song=song, **drums, hits=[[36, 16, 85]])
        call("midi.notes", True, song=song, **drums, end=250, strength=125)
        bend = dict(lane, song=curve["song"], channel=1, controller=-1)
        pitch = call(
            "midi.lane",
            **bend,
            operation="ramp",
            start=0,
            end=100,
            spacing=50,
            **{"from": 1, "to": 16383},
        )
        assert pitch["points"] == [[0, 1], [50, 8192], [100, 16383]]
        call("midi.write", path="lanes.mid", song=pitch["song"])
        loaded = call("midi.read", path="lanes.mid")["song"]
        assert call("midi.lane", **dict(bend, song=loaded))["points"] == pitch["points"]
        cleared = call(
            "midi.lane",
            **dict(lane, song=loaded),
            operation="clear",
            start=100,
            end=200,
        )
        assert cleared["removed"] == 2
        assert call("midi.lane", **dict(lane, song=cleared["song"]))["points"] == [
            [0, 0],
            [250, 100],
        ]
        assert (
            call("midi.lane", **dict(bend, song=cleared["song"]))["points"]
            == pitch["points"]
        )
        for override in [
            dict(track=99),
            dict(channel=16),
            dict(controller=128),
            dict(operation="clear", start=1),
            dict(operation="ramp", start=0, end=5000, **values),
            dict(operation="ramp", controller=-1, start=0, end=1, **{"from": 16384}),
        ]:
            call("midi.lane", True, **dict(lane, **override))
        silent = call(
            "midi.lane", **lane, operation="ramp", start=0, end=0, **{"from": 0}
        )
        call("midi.render", song=silent["song"], path="silent.wav")
        assert not any((folder / "silent.wav").read_bytes()[44:])
        call("midi.write", path="notes.mid", song=song)
        assert call("midi.read", path="notes.mid")["song"] == song
        assert call("midi.convert", song=song, name="Notes", stepMs=125)["clip"] == clip
        call("midi.render", song=song, path="test.wav")
        assert (folder / "test.wav").read_bytes()[:4] == b"RIFF"
        import wave

        chips = call("audio.chips")["chips"]
        assert {"studio", "nes", "dmg", "sid"} <= set(chips)
        renders = set()
        for chip in chips:
            call("midi.render", song=song, chip=chip, path=chip + ".wav")
            with wave.open(str(folder / (chip + ".wav"))) as stream:
                assert stream.getnframes() == 11025
                samples = stream.readframes(11025)
                assert any(samples) and samples not in renders, chip
                renders.add(samples)
        for chip in ("sn76489", "ym2413", "ym2612"):
            call("midi.vgm", song=song, chip=chip, path=chip + ".vgm")
            data = (folder / (chip + ".vgm")).read_bytes()
            assert (
                data.startswith(b"Vgm ")
                and int.from_bytes(data[4:8], "little") == len(data) - 4
            )
            assert int.from_bytes(data[24:28], "little") == 22050 and data[-1] == 0x66
        # Compare single test strikes across the 16 stock instrument families.
        patches = set()
        for family in range(16):
            probe = dict(
                format=0,
                division=480,
                tracks=[
                    [
                        [0, f"c0{family*8:02x}"],
                        [0, "903c60"],
                        [120, "803c00"],
                        [120, "ff2f"],
                    ]
                ],
            )
            filename = f"patch-{family}.wav"
            call("midi.render", song=probe, path=filename)
            sample = (folder / filename).read_bytes()[44:]
            assert any(sample) and sample not in patches
            patches.add(sample)
        print("Chip rendering passed", chips, flush=True)
        (folder / "bad.mid").write_bytes((folder / "notes.mid").read_bytes()[:-1])
        call("midi.read", True, path="bad.mid")
        for fmt in [1, 2]:
            song = dict(
                format=fmt,
                division=480,
                tracks=[
                    [[0, "ff5107a120"], [480, "ff510f4240"], [960, "ff2f"]],
                    [
                        [0, "904064"],
                        [0, "90437f"],
                        [240, "b0407f"],
                        [480, "904000"],
                        [600, "e00060"],
                        [840, "b04000"],
                        [960, "804300"],
                        [960, "ff2f"],
                    ],
                ],
            )
            path = f"type{fmt}.mid"
            call("midi.write", path=path, song=song)
            assert call("midi.read", path=path)["song"] == song
            converted = call(
                "midi.convert", song=song, track=1, name="Gem", stepMs=125, mode="arp"
            )
            assert (
                converted["steps"] == (12 if fmt == 1 else 8) and converted["warnings"]
            )
            assert converted["peakVoices"] == 2 and converted["mutedSteps"] == 0
            assert converted["trimmedMs"] == 0
        print("MIDI 0/1/2, timing, polyphony, WAV and truncation passed", flush=True)
        if any(t["name"] == "tracker.read" for t in tools):
            for ext, data in modules():
                path = "Phrase." + ext
                (folder / path).write_bytes(data)
                result = call("tracker.read", path=path)
                reduced = call(
                    "midi.convert",
                    song=result["song"],
                    name="Phrase",
                    stepMs=120,
                    track=0,
                )
                pitches = reduced["clip"].split("|")[2].split(",")
                expected = (
                    ["523", "659", "784", "1047"]
                    if ext == "s3m"
                    else ["262", "330", "392", "523"]
                )
                assert pitches[:4] == expected, (result, pitches)
                print(ext, result["report"], pitches[:4], flush=True)
                if ext == "xm":
                    clip = reduced["clip"]
            (folder / "bad.xm").write_bytes(b"bad")
            call("tracker.read", True, path="bad.xm")
        # Both piano rolls use the same validated edits as their MCP previews.
        source = json.loads((root / "examples/Gem Audio.picoscene").read_text())[
            "tiles"
        ]["rules"][0][4]
        before = call("studio.status")
        for family in ("music", "fx"):
            result = call("audio.preview", clip=source, family=family)
            assert result["clip"] == source and result["family"] == family
        call("audio.preview", True, clip="invalid", family="music")
        call("audio.preview", True, clip=source, family="other")
        assert call("studio.status") == before
        first = call("audio.note", clip=source, step=0)
        assert first["length"] == 1 and first["clip"] == source
        held = call("audio.note", clip=source, step=0, length=2)
        assert call("audio.note", clip=held["clip"], step=1, length=1)["clip"] == source
        moved = call("audio.note", clip=source, step=0, start=1)
        assert call("audio.note", clip=moved["clip"], step=1, start=0)["clip"] == source
        for bad in (dict(length=0), dict(length=3), dict(start=32), dict(hz=1)):
            call("audio.note", True, clip=source, step=0, **bad)
        song = call("midi.from_clip", clip=source)["song"]
        notes = call("midi.notes", song=song)["notes"]
        first = notes[0]
        trimmed = call("midi.notes", song=song, index=first["index"], remove="note")
        assert len(trimmed["notes"]) == len(notes) - 1
        assert len(trimmed["song"]["tracks"][0]) == len(song["tracks"][0]) - 2
        call(
            "midi.notes", True, song=song, index=first["index"], remove="note", grid=10
        )
        call("midi.notes", True, song=song, track=99, remove="track")
        assert first["start"] == 0 and first["end"] == 125
        changed = call(
            "midi.notes",
            song=song,
            index=first["index"],
            end=250,
            start=30,
            key=first["key"] + 1,
        )
        assert changed["notes"][0]["start"] == 30 and changed["notes"][0]["end"] == 250
        assert changed["notes"][0]["key"] == first["key"] + 1
        assert [e for e in changed["song"]["tracks"][0] if e[1][0] not in "89"] == [
            e for e in song["tracks"][0] if e[1][0] not in "89"
        ]
        assert call("midi.notes", song=song)["notes"] == notes
        for bad in (dict(index=0), dict(key=128), dict(start=126), dict(end=-1)):
            call(
                "midi.notes", True, **dict(dict(song=song, index=first["index"]), **bad)
            )
        print("Game step and MIDI note movement and edge resizing passed", flush=True)

        # Exercise the sequencer transport without opening any hardware.
        def live(op, reject=False, **args):
            return call("midi.live", reject, operation=op, **args)

        assert not live("status")["open"]
        live("open", input="virtual", output="silent", confirm=True)
        for malformed in ("90", "903c", "907f80", "zz"):
            live("event", True, hex=malformed)
        for _ in range(130):
            repeated = live("event", hex="903c40")
        assert repeated["heldTruncated"] and len(repeated["held"]) == 128
        for _ in range(129):
            released = live("event", hex="803c00")
        assert not released["heldTruncated"] and len(released["held"]) == 1
        assert not live("event", hex="803c00")["held"]
        live("event", hex="b0407f")
        live("event", hex="903c40")
        closed = live("close", confirm=True)
        assert not closed["held"] and not closed["sustain"] and not closed["heldTruncated"]
        live("open", True, input="virtual")
        live("open", True, input="unlisted device", confirm=True)
        live("open", True, input="virtual", output="unlisted device", confirm=True)
        live(
            "open",
            True,
            input="virtual",
            output="silent",
            monitorKeys=True,
            confirm=True,
        )
        assert live(
            "open", input="virtual", output="desktop", monitorKeys=True, confirm=True
        )["monitorKeys"]
        assert not live("close", confirm=True)["monitorKeys"]
        assert live("open", input="virtual", output="silent", confirm=True)["open"]
        live("play", True, confirm=True)
        live("record", True)
        assert live("record", confirm=True)["recording"]
        live("close", True, confirm=True)
        live("play", True, confirm=True)
        for msg in ("00", "90ff00", "f001f7", "b002", "zz"):
            live("event", True, hex=msg)
        assert not live("status")["events"]
        monitored = live("event", hex="b00b0c")
        assert (
            monitored["events"] == 1
            and monitored["controller"] == 11
            and monitored["channel"] == 0
        )
        shutil.copy(root / "examples/Audio/Firefly.mid", folder / "monitor.mid")
        sample_events = call("midi.read", path="monitor.mid")["song"]["tracks"][0]
        for kind, pressed in [("9", True), ("8", False)]:
            data = next(msg for _, msg in sample_events if msg.startswith(kind))
            note = live("event", hex=data)
            assert note["pressed"] == pressed and note["key"] == int(data[2:4], 16)
            assert note["recordedNotes"] == 1 and note["elapsedMs"] >= 0
            assert note["held"] == (
                [
                    dict(
                        channel=note["channel"],
                        key=note["key"],
                        velocity=note["velocity"],
                    )
                ]
                if pressed
                else []
            )
        original = live("cancel")["song"]
        assert original["tracks"] == [[]]
        live("record", confirm=True)
        strike = next(msg for _, msg in sample_events if msg.startswith("9"))
        held = live("event", hex=strike)
        time.sleep(0.04)
        progress = live("status")
        assert progress["tick"] > held["tick"] and progress["held"] == held["held"]
        ended = live("stop")
        assert not ended["held"] and not ended["recordedNotes"]
        (pair,) = call("midi.notes", song=ended["song"])["notes"]
        assert (
            pair["track"] == 1
            and pair["end"] > pair["start"]
            and pair["key"] == held["key"]
        )
        assert live("undo")["song"] == original
        for bad in (
            dict(mode="replace", track=3),
            dict(mode="x"),
            dict(countIn=17),
            dict(clock=True, firstNote=True),
            dict(loopTicks=-1),
            dict(latencyMs=-501),
        ):
            live("record", True, confirm=True, **bad)
        assert live("record", confirm=True, countIn=3)["beatsLeft"] > 0
        assert live("event", hex=strike)["events"] == 0
        assert live("cancel")["song"] == original
        assert live("record", confirm=True, clock=True)["waitingForClock"]
        assert live("event", hex=strike)["events"] == 0
        assert not live("event", hex="f8")["waitingForClock"]
        live("event", hex=strike)
        live("event", hex="f8")
        assert live("event", hex="b0407f")["sustain"] == [0]
        assert live("event", hex="b04000")["sustain"] == []
        assert live("event", hex="b07b00")["held"] == []
        live("event", hex="f8")
        (pair,) = call("midi.notes", song=live("stop")["song"])["notes"]
        assert pair["start"] == 0 and pair["end"] == 20
        assert live("undo")["song"] == original
        assert live(
            "record", confirm=True, clock=True, loopTicks=120, mode="overdub", track=0
        )["waitingForClock"]
        live("event", hex="f8")
        live("event", hex=strike)
        live("event", hex="f8")
        time.sleep(0.85)
        gap = live("snapshot")
        assert (
            gap["waitingForClock"]
            and gap["clockLosses"] == 1
            and gap["maxPollGapMs"] > 0
        )
        assert not gap["inputDisconnected"] and not gap["held"]
        assert not live("event", hex="f8")["waitingForClock"]
        assert live("cancel")["song"] == original
        assert live("record", confirm=True, firstNote=True, loopTicks=40)[
            "waitingForNote"
        ]
        time.sleep(0.025)
        live("event", hex=strike)
        time.sleep(0.09)
        snap = live("snapshot")
        assert snap["recording"] and snap["pass"] >= 2
        looped = live("stop")["song"]
        (pair,) = call("midi.notes", song=looped)["notes"]
        assert pair["start"] == 0 and pair["end"] == 40
        live("record", confirm=True, mode="overdub", track=1, firstNote=True)
        live("event", hex=strike)
        layer = live("stop")["song"]
        assert (
            len(call("midi.notes", song=layer)["notes"]) == 2
            and len(layer["tracks"]) == 2
        )
        trimmed = call("midi.notes", song=layer, remove="track", track=0)
        assert len(trimmed["song"]["tracks"]) == 1 and trimmed["notes"][0]["track"] == 0
        call("midi.notes", True, song=trimmed["song"], remove="track", track=0)
        live("record", confirm=True, mode="replace", track=1, firstNote=True)
        live("event", hex=strike)
        replaced = live("stop")["song"]
        (note,) = call("midi.notes", song=replaced)["notes"]
        assert note["end"] > note["start"]
        quant = call("midi.notes", song=replaced, grid=125, track=1)["notes"][0]
        assert quant["end"] - quant["start"] >= 125
        call("midi.notes", True, song=replaced, grid=0)
        short = call(
            "midi.notes", song=replaced, index=note["index"], start=29, end=67
        )["song"]
        assert call("midi.convert", song=short, name="Test", stepMs=125, track=1)[
            "audible"
        ]
        late = call(
            "midi.notes", song=replaced, index=note["index"], start=4100, end=4300
        )["song"]
        silent = call("midi.convert", song=late, name="Test", stepMs=125, track=1)
        assert not silent["audible"] and silent["omitted"] and silent["warnings"]
        assert call(
            "midi.convert", song=late, name="Test", stepMs=125, track=1, startMs=4250
        )["audible"]
        assert live("undo")["song"] == layer
        assert live("undo")["song"] == looped
        live("play", True, confirm=True, track=1, mute=[1])
        assert live("play", confirm=True, track=1, startTick=5)["playing"]
        live("stop")
        assert live("undo")["song"] == original
        live("record", confirm=True)
        for msg in ("b00b0c", "b00b1a"):
            assert live("event", hex=msg)["lastHex"] == msg
            time.sleep(0.02)
        recorded = live("stop")["song"]
        assert [e[1] for e in recorded["tracks"][1]] == ["b00b0c", "b00b1a"]
        assert recorded["tracks"][1][1][0] > recorded["tracks"][1][0][0]
        assert live("undo")["song"] == original
        assert live("redo")["song"] == recorded
        assert live("play", confirm=True)["playing"]
        for _ in range(100):
            if not live("status")["playing"]:
                break
            time.sleep(0.01)
        assert live("status")["played"] == 2
        live("panic")
        live("close", True)
        assert not live("close", confirm=True)["open"]
        live("event", True, hex="b00b0c")
        reference = call("midi.read", path="monitor.mid")["song"]
        live("open", input="virtual", output="silent", song=reference, confirm=True)
        for mute in ([0], []):
            live("record", confirm=True, mode="overdub", track=0, mute=mute)
            time.sleep(0.04)
            assert bool(live("status")["backingNotes"]) == bool(not mute)
            assert live("cancel")["song"] == reference
        live("close", confirm=True)
        print(
            "Virtual MIDI monitoring, takes, Undo, playback and port release passed",
            flush=True,
        )
        call("project.create", path="tile-profile", example="tiles")
        assert "profile" in call("graph.list")["actions"]
        nodes = [dict(type="trigger",op="start",x=0,y=0),
                 dict(type="action",op="profile",value="on",input=0,x=260,y=0),
                 dict(type="action",op="every",value="beat=125",input=0,x=260,y=130)]
        before = call("graph.list")["rules"]
        edit("graph.apply", nodes=nodes, preview=True)
        assert call("graph.list")["rules"] == before
        edit("graph.apply", nodes=nodes)
        call("play.start")
        call("play.input",key="Enter")
        time.sleep(.62)
        profile = call("play.inspect")["tile"]["profile"]
        assert profile["enabled"] and 0 < len(profile["frameMs"]) <= 24
        assert "FPS" in profile["summary"]
        call("play.stop")
        edit("studio.undo")
        assert call("graph.list")["rules"] == before
        # A separate copy keeps destructive test choices away from the example.
        call("project.create", path="storage-test", example="honeybound")
        scene_rules = call("graph.list")
        for op, value in (("lowPower", "off"), ("setSetting", "difficulty=-2"),
                          ("getSetting", "difficulty"), ("deleteSetting", "difficulty"),
                          ("save", "first"), ("load", "first"), ("deleteSave", "first")):
            assert op in scene_rules["actions"]
            edit("graph.add_step", index=0, op=op, value=value, preview=True)
        for op, value in (("lowPower", "no"), ("setSetting", "music=3"),
                          ("deleteSave", "../first"), ("setSetting", "difficulty=1000000")):
            call("graph.add_step", True, revision=scene_rules["revision"], index=0,
                 op=op, value=value, preview=True)
        assert call("graph.list")["rules"] == scene_rules["rules"]
        power = edit("graph.add_step", index=0, op="lowPower")
        edit("graph.update_node", nodeId=power["nodeId"], choice="Allow dimming")
        assert call("graph.list")["nodes"][power["index"]]["value"] == "on"
        edit("studio.undo")
        edit("studio.undo")
        assert call("graph.list")["rules"] == scene_rules["rules"]
        info = call("flow.inspect")
        graph = info["graph"]
        graph["n6"].update(choices=["Start", "Load", "Erase", "Reset", "Story", "Settings"],
                           to=["n50", "n53", "n54", "n55", "n21", "n30"])
        del graph["n6"]["resume"]
        for node, kind, value, targets in (
                ("n50", "setSetting", "difficulty=2", ["n51"]),
                ("n51", "settingIs", "difficulty=2", ["n52", "n8"]),
                ("n52", "save", "slot2", ["n1"]),
                ("n53", "load", "slot2", ["n6"]),
                ("n54", "deleteSave", "slot2", ["n6"]),
                ("n55", "deleteSetting", "difficulty", ["n6"])):
            assert kind in info["settingsAndSaves"]
            graph = edit("flow.edit", graph=graph, operation="put", id=node,
                         node=dict(kind=kind, value=value, to=targets))["graph"]
        for node, changes in (("n50", dict(value="sound=2")), ("n52", dict(to=["n6"])),
                              ("n53", dict(value="../save")), ("n51", dict(to=["n51","n8"]))):
            call("flow.check", True, graph={**graph, node:dict(graph[node], **changes)})
        assert "n50" not in call("flow.inspect")["graph"]
        assert call("flow.check", graph=graph)["valid"]
        edit("flow.save", graph=graph, overwrite=True)

        def select_storage_button(index):
            edit("play.project")
            for key in ["J"] + ["Down"] * index + ["Return"]:
                call("play.input", key=key)
            game = call("play.inspect")["game"]
            if index == 0:
                call("play.input", key="Space")
                paused = call("play.inspect")["game"]
                assert "Paused" in paused["report"]
                call("play.input", key="J")
                time.sleep(.15)
                assert call("play.inspect")["game"]["state"] == paused["state"]
                call("play.input", key="Space")
                assert "Playing" in call("play.inspect")["game"]["report"]
            call("play.stop")
            return game
        assert select_storage_button(1)["screen"] == "n6"
        assert select_storage_button(0)["checkpoint"] == "Saved"
        assert select_storage_button(1)["checkpoint"] == "Resumed"
        assert select_storage_button(2)["settings"] == {"difficulty":2}
        assert select_storage_button(1)["screen"] == "n6"
        assert select_storage_button(3)["settings"] == {}

        call("project.create", path="Honeybound", example="honeybound")
        fitted = call("studio.view", target="tiles")["camera"]
        call("studio.view", True, motion="fit", dx=1)
        call("studio.view", True, motion="pan", dx=0)
        call("studio.view", True, motion="orbit", dy=30)
        call("studio.view", True, target="scene", motion="zoom", dy=-5)
        assert call("studio.view", motion="zoom", dy=-100, preview=True)["camera"] == fitted
        zoomed = call("studio.view", motion="zoom", dy=-100)["camera"]
        assert zoomed["cell"] > fitted["cell"]
        moved = call("studio.view", target="tiles", motion="pan", dx=50, dy=-25)["camera"]
        assert moved["origin"] == [zoomed["origin"][0]+50, zoomed["origin"][1]-25]
        assert call("studio.view", motion="fit")["camera"] == fitted
        graph = call("flow.inspect")["graph"]
        levels = [node for node in graph.values() if node.get("kind") == "level"]
        assert len(levels) == 6 and all(node["checkpoint"] for node in levels)
        pages = [n for n in graph.values() if n.get("story")]
        assert len(pages) == 8 and all(n["kind"] == "splash" and n["art"] for n in pages)
        finale = graph[graph["n9"]["to"][0]]["to"][0]
        assert graph[finale]["title"].startswith("VICTORY") and graph[finale]["to"] == ["n7"]
        assert graph["n9"]["to"][1] == "n9"
        def change_pages(node, text):
            return edit("flow.edit", operation="put", id=node,
                        node=dict(graph[node], story=text))["graph"]
        for invalid in ("B"*33, "A\nB\nC\nD", "A\n\n"*12+"B", 3):
            call("flow.check", True, graph=change_pages(finale, invalid))
        call("flow.check", True, graph=change_pages("n6", "Wrong screen"))
        draft = change_pages(finale, "BEAR\nWho gets the bill?\n\nQUEEN\nYou do.")
        assert call("flow.check", graph=draft)["valid"]
        assert call("flow.inspect")["graph"] == graph
        assert all((folder / "Honeybound" / node["scene"]).is_file() for node in levels)
        assert not call("tiles.inspect")["playError"]
        assert call("build.check")["dataBytes"] > 0
        initial = edit("build.checkpoint", preview=True)
        assert not initial["written"] and len(initial["checkpoints"]) == 6
        assert all(row["status"] == "unknown" for row in initial["checkpoints"])
        def route(op, reject=False, **fields):
            return call("play.route", reject, revision=call("studio.status")["revision"], operation=op, **fields)

        def project_run(target, doc, **options):
            args = dict(target=target, route=doc, **options)
            plan = edit("build.play", **args)
            assert not plan["launched"]
            return edit("build.play", confirm=True, digest=plan["digest"],
                        routeDigest=plan["routeDigest"], **args)

        example = {"example": "honeybound"}
        run = project_run("desktop", example)
        assert not run["trace"] and "profile" not in run
        traced = project_run("desktop", example, trace=True)
        assert traced["route"] == run["route"]
        profile = traced["profile"]
        assert len(profile["updateUs"]) == 1175 and profile["medianUs"] <= profile["p95Us"] <= profile["maxUs"]
        spans = profile["intervals"]
        assert [x["name"] for x in spans] == [x["name"] for x in traced["route"]["checkpoints"]]
        for span in spans:
            start = span["first"]
            values = sorted(profile["updateUs"][start:start + span["ticks"]])
            assert span["p95Us"] == values[(95 * len(values) - 1) // 100]
        plain = edit("build.play", target="desktop", route=example)
        call("build.play", True, revision=call("studio.status")["revision"], target="desktop", route=example,
             trace=True, confirm=True, digest=plain["digest"], routeDigest=plain["routeDigest"])
        assert not run["difference"] and run["ticks"] == 1175 and run["gameMs"] == 163900
        points = {p["name"]: p["state"] for p in run["route"]["checkpoints"]}
        for name in ("Tax logo", "Tax notice", "Deduction", "Appeal", "Witnesses", "Books", "Audit", "Tax refund"):
            assert points[name] == {"kind": "splash", "choice": 0}
        assert points["One jar"]["choice"] == 1 and points["Receipt"]["choice"] == 5
        assert points["Victory"]["kind"] == "over"
        assert len(points) == 59 and points["Pit death"]["outcome"] == "failed"
        for course, width in enumerate((90, 102, 114, 129, 144), 1):
            middle = points[f"Course {course} midway"]
            finish = points[f"Course {course} clear"]
            assert middle["outcome"] == "playing" and .4*width < middle["position"][0] < .6*width
            assert finish["outcome"] == "won" and round(finish["position"][0]) == width-2
        for label in ("Roar I", "Roar P"):
            assert points[label]["actions"] == ["Roar"] and points[label]["timers"]["Ready"] == 6000
        assert points["Course 1 opening"]["counters"]["Stomps"] == 1
        assert points["Course 1 opening"]["hp"] == 100
        assert points["Retry"]["hp"] == 100 and points["Held jump"]["actions"] == ["Jump"]
        assert [points[f"Wing {i}"]["counters"]["QueenHP"] for i in range(1,9)] == list(range(7,-1,-1))
        for attack in ("Sting hit", "Sting dodge", "Gust hit", "Gust dodge"):
            loss = points[attack+" warning"]["hp"] - points[attack]["hp"]
            assert loss == (18 if attack.endswith("hit") else 0)
        assert points["Wing 4"]["outcome"] == "playing"
        assert points["Wing 8"]["outcome"] == "won" and points["Continue"]["save"] == "Resumed"
        saved = run["route"]
        route("saveProject", name="fight", route=saved, preview=True)
        assert not (folder / "Honeybound/fight.trail.json").exists()
        route("saveProject", name="fight", route=saved)
        route("saveProject", name="fight", route=saved, reject=True)
        route("loadProject", name="../fight", reject=True)
        assert route("loadProject", name="fight")["route"] == saved
        assert not project_run("desktop", saved)["difference"]
        shorter = deepcopy(saved)
        shorter["steps"][9]["repeat"] -= 1
        diff = project_run("desktop", shorter)["difference"]
        assert diff["field"] == "input" and diff["step"] == 10
        assert diff["expected"]["repeat"] == 6 and diff["actual"]["repeat"] == 5
        changed = deepcopy(saved)
        next(p for p in changed["checkpoints"] if p["name"] == "Pit death")["state"]["hp"] = 44
        diff = project_run("desktop", changed)["difference"]
        assert diff["name"] == "Pit death" and diff["expected"] == 44 and diff["actual"] == points["Pit death"]["hp"]
        rev = call("studio.status")["revision"]
        for invalid in ({"steps":[]}, {"steps":[dict(key="Home",ms=10,checkpoint="Start")]},
                        {"steps":[dict(key="J",ms=1,repeat=256,checkpoint="Start")]},
                        {"steps":[dict(key="J",ms=10,checkpoint="Same")]*2}):
            call("build.play",True,revision=rev,target="desktop",route=invalid)
        plan = edit("build.play", target="device", route=example, port="fake")
        assert not plan["launched"]
        for target in ("desktop","device"):
            call("build.play",True,revision=rev,target=target,route=example,port="fake",
                 confirm=True,digest=plan["digest"],routeDigest=plan["routeDigest"])

        def finish_route():
            for _ in range(150):
                status = call("play.inspect")["route"]
                if status["mode"] == "idle":
                    return status
                time.sleep(.02)
            raise AssertionError(status)

        original = call("studio.status")
        assert route("record", preview=True)["mode"] == "idle"
        assert not call("studio.status")["playing"]
        assert route("record")["mode"] == "record"
        call("play.input", key="J", mode="press")
        time.sleep(.14)
        call("play.input", key="J", mode="release")
        time.sleep(.14)
        route("stop")
        ref = call("play.inspect", includeRoute=True)["route"]["recording"]
        assert ref["initial"]["grounded"] and ref["revision"] == original["revision"]
        assert min(f["state"]["position"][1] for f in ref["frames"]) < 8
        events = [e for f in ref["frames"] for e in f["input"]]
        assert events == [{"key": "J", "down": True}, {"key": "J", "down": False}]
        converted = route("fromRecording")["route"]["steps"]
        assert any(row["key"]=="J" for row in converted)
        assert converted[-1]["checkpoint"]=="End of take"
        path = folder / "Honeybound/scenes/jump.route.json"
        route("save", name="../jump", reject=True)
        route("save", name="jump", preview=True)
        assert not path.exists()
        route("save", name="jump")
        assert json.loads(path.read_text()) == ref
        route("save", name="jump", reject=True)
        assert route("clear")["canRestore"]
        route("restore")
        assert call("play.inspect", includeRoute=True)["route"]["recording"] == ref
        route("clear")
        route("replay", reject=True)
        route("load", name="jump")
        call("studio.panels", panel="inspector", open=True)
        route("replay")
        call("studio.panels", panel="inspector", open=False)
        frozen = call("play.inspect")
        assert frozen["tile"]["mode"] == "paused"
        time.sleep(.06)
        assert call("play.inspect")["route"]["elapsedMs"] == frozen["route"]["elapsedMs"]
        call("studio.panels", panel="inspector", open=True)
        call("play.start")
        call("play.input", True, key="Left")
        assert finish_route()["result"] == "Matched"
        route("compare")
        diff = finish_route()["difference"]
        call("studio.panels", panel="inspector", open=False)
        assert diff["field"] == "input" and diff["expected"] and not diff["actual"]
        assert call("play.inspect", includeRoute=True)["route"]["recording"] == ref
        route("clear")
        assert call("studio.status")["revision"] == original["revision"]
        assert not call("studio.status")["modified"]
        path.write_text('{"format":"wrong"}')
        route("load", name="jump", reject=True)
        path.write_text(json.dumps(ref))
        call("scene.open", path="Honeybound/scenes/Royal Apiary.picoscene")
        route("load", name="jump", reject=True)
        assert call("project.inspect")["settings"]["inputs"]["Roar"] == {"desktop":["I","P"],"device":["I","P"]}
        for action, bad, good in (("travelPercent","0","85"), ("stomp","0","12"), ("stun","4,-1","3,1500")):
            before = call("graph.list")
            node = next(n for n in before["nodes"] if n["op"] == action)
            target = dict(nodeId=node["nodeId"], revision=before["revision"])
            call("graph.update_node", True, **target, value=bad)
            proposed = call("graph.update_node", preview=True, **target, value=good)
            assert call("graph.list")["nodes"] == before["nodes"]
            call("graph.update_node", **target, value=good)
            assert call("graph.list")["nodes"] == proposed["nodes"]
            edit("studio.undo")
            assert call("graph.list")["nodes"] == before["nodes"]
        apiary = call("graph.list")
        assert not any(n["op"]=="retryPost" for n in apiary["nodes"])
        post = dict(index=0, op="retryPost", value="5,8")
        call("graph.add_step", True, revision=apiary["revision"], **dict(post,value="-1,8"))
        edit("graph.add_step", preview=True, **post)
        assert call("graph.list")["nodes"] == apiary["nodes"]
        added = edit("graph.add_step", **post)
        assert call("graph.list")["nodes"][added["index"]]["value"] == "5,8"
        edit("studio.undo")
        assert call("graph.list")["nodes"] == apiary["nodes"]
        assert not any("signal:Stomp" in row["message"] for row in call("studio.problems")["issues"])
        assert "flight" in apiary["actions"]
        climb = next(n for n in apiary["nodes"] if n["op"] == "flight" and n["value"].endswith(",520"))
        assert climb["caption"] == "Fly formation"
        target = dict(nodeId=climb["nodeId"], revision=call("studio.status")["revision"])
        call("graph.update_node", True, **target, value="3,6,4,2,0,-2,0")
        target["value"] = "3,6,4,2,0,-2,520"
        preview = call("graph.update_node", preview=True, **target)
        assert call("graph.list")["nodes"] == apiary["nodes"]
        call("graph.update_node", **target)
        assert call("graph.list")["nodes"] == preview["nodes"]
        call("studio.undo", revision=call("studio.status")["revision"])
        assert call("graph.list")["nodes"] == apiary["nodes"]
        call("project.create", path="Village", example="village")
        assert len(call("scene.objects")["objects"]) == 13
        assert call("build.check")["dataBytes"] > 0
        for invalid in (
            {"preset": "honeybound"},
            {"preset": "village"},
            {"preset": "king"},
            {"preset": "kingRebuilt"},
            {"example": "adventure"},
            {"preset": "tiles", "example": "tiles"},
        ):
            call("project.create", True, path="bad-catalog", **invalid)
            assert not (folder / "bad-catalog").exists()
        for kind in ("room", "tiles", "adventure"):
            path = "empty-" + kind
            project = Path(call("project.create", path=path, preset=kind)["project"]).resolve()
            scenes = list(project.parent.rglob("*.picoscene"))
            assert len(scenes) == 1
            assert not list(project.parent.rglob("*.picoasset"))
            assert not list(project.parent.rglob("*.png"))
            data = json.loads(scenes[0].read_text())
            assert not data.get("objects") and not data.get("rules")
            if kind == "tiles":
                game = data["tiles"]
                assert (
                    game["plain"] and not game.get("actors") and not game.get("rules")
                )
                assert "".join(game["rows"]).replace(".", "") == "P"
                assert all(frame == "0" * 64 for frame in game["frames"] + game["art"])
                call("play.start")
                call("play.stop")
                call("build.app", path="empty-tiles.py")
                art = [dict(frame=0, pixels="1" * 64)]
                edit("tiles.edit", sprites=art, preview=True)
                assert call("tiles.inspect")["sprites"][0]["pixels"] == "0" * 64
                edit("tiles.edit", sprites=art)
                edit("studio.undo")
                assert call("tiles.inspect")["sprites"][0]["pixels"] == "0" * 64
                edit("studio.redo")
                edit("scene.save", overwrite=True)
                assert len(list(project.parent.rglob("*.picoasset"))) == 1
                call("project.open", path=str(project.relative_to(folder)))
                assert call("tiles.inspect")["sprites"][0]["pixels"] == "1" * 64
            elif kind == "adventure":
                assert (
                    not data["adventure"]["background"]
                    and not data["adventure"]["cast"]
                )
            else:
                assert "tiles" not in data and "adventure" not in data
        call("project.create", path="audio-roundtrip", example="tiles")
        converted = call(
            "midi.convert", song=reference, name="Firefly", track=0, includeSource=True
        )
        assert converted["steps"] == 16 and converted["clip"].startswith("Firefly|125|")
        call("midi.render", clip=converted["clip"], path="game-preview.wav")
        assert (folder / "game-preview.wav").stat().st_size == 44 + 2 * 22050 * 2
        call(
            "midi.render",
            True,
            clip=converted["clip"],
            song=reference,
            path="mixed.wav",
        )
        assert not (folder / "mixed.wav").exists()
        payload = dict(
            clip=converted["clip"],
            source=converted["source"],
            replace=True,
            saveScene=True,
        )
        assert edit("audio.music.add", preview=True, **payload)["editable"]
        project_folder = folder / "audio-roundtrip"
        assert not (project_folder / "assets/audio/sources").exists()
        initial = call("graph.list")
        call(
            "audio.music.add", True, revision=initial["revision"], clip="Silent|125|0,0"
        )
        call(
            "audio.music.add",
            True,
            revision=initial["revision"],
            **dict(payload, source={"song": reference, "track": 600}),
        )
        assert call("graph.list")["nodes"] == initial["nodes"]
        result = edit("audio.music.add", **payload)
        assert not result["modified"] and not result["replaced"]
        node = result["nodeId"]
        call("audio.music.add", True, revision=result["revision"], clip=payload["clip"])
        update = edit("audio.music.add", once=True, **dict(payload, saveScene=False))
        assert update["replaced"] and update["nodeId"] == node
        assert [
            n["op"] for n in call("graph.list")["nodes"] if n["op"].startswith("music")
        ] == ["musicOnce"]
        edit("studio.undo")
        assert call("audio.music.edit", nodeId=node)["source"] == payload["source"]
        call("project.open", path="audio-roundtrip/audio-roundtrip.picoproject")
        assert call("audio.music.edit", nodeId=node)["source"]["song"] == reference
        assert len(list((project_folder / "assets/audio/sources").glob("*.json"))) == 1
        # A saved project variant and the built-in share their title, never their payload.
        edit("graph.update_node", nodeId=node, stepMs=150)
        edit("scene.save", overwrite=True)
        edit("graph.update_node", nodeId=node, stepMs=135)
        options = call("graph.presets", nodeId=node)["choices"]
        variants = [c for c in options if c["label"].startswith("Firefly")]
        assert (
            len({c["label"] for c in variants}) == 3
            and len({c["value"] for c in variants}) == 3
        )
        for c in variants:
            draft = edit(
                "graph.update_node", nodeId=node, choice=c["label"], preview=True
            )
            assert (
                next(n["value"] for n in draft["nodes"] if n["nodeId"] == node)
                == c["value"]
            )
        edit("studio.undo")
        print(
            "Editable MIDI, preview, replacement, scene save and Undo passed",
            flush=True,
        )
        # Level and manifest changes never target a user's project.
        chest = shutil.copytree(root / "examples/Locked Chest", folder / "chest")
        call("project.open", path="chest/Locked Chest.picoproject")
        (chest / "graphs" / "unused.picoasset").write_text("damaged")
        assert call("build.check")["rooms"] == 1
        index = {x["name"]: x for x in call("project.inspect")["assets"]}
        assert index["unused.picoasset"]["issue"]
        step, crystal, music = (index[n]["id"] for n in ("Step", "Crystal", "Firefly"))

        def asset(op, **kwargs):
            return edit("project.asset", operation=op, confirm=True, **kwargs)

        source = chest / index["Firefly"]["path"]
        source.rename(folder / "original.picoasset")
        call("build.check", True)
        assert any(
            e["kind"] == "missing" and e["id"] == music
            for e in asset("inspect")["assets"]
        )
        asset("restore", id=music, path="original.picoasset")
        assert call("build.check")["rooms"] == 1
        call(
            "project.asset",
            True,
            operation="delete",
            id=step,
            confirm=True,
            revision=call("studio.status")["revision"],
        )
        asset("rename", id=step, name="Footstep")
        plan = asset("replace", id=step, replacement=crystal, preview=True)
        assert len(plan["files"]) == 3 and len(plan["parents"]) == 1
        before = {p: (chest / p).read_bytes() for p in plan["files"]}
        result = asset("replace", id=step, replacement=crystal)
        for p, original in before.items():
            assert (chest / result["backup"] / p).read_bytes() == original
            assert step.encode() not in (chest / p).read_bytes()
        assert call("build.check")["rooms"] == 1
        assert (chest / asset("delete", id=step)["path"]).exists()
        (folder / "test.ttf").write_bytes(b"font source")
        assert (
            chest / asset("import", path="test.ttf")["path"]
        ).read_bytes() == b"font source"
        chest_id = next(
            o["objectId"]
            for o in call("scene.inspect")["document"]["objects"]
            if o.get("event", {}).get("give") == "Gold"
        )
        expected = edit("object.behavior", id=chest_id, saveAs="Reward", preview=True)[
            "key"
        ]
        assert expected not in {p["key"] for p in call("graph.presets")["behaviors"]}
        edit("object.behavior", id=chest_id, saveAs="Reward", confirm=True)
        assert expected in {p["key"] for p in call("graph.presets")["behaviors"]}
        print(
            "Asset diagnostics, restore, nested replacement, recovery and behavior groups passed",
            flush=True,
        )
        call("scene.open", path="Gem Audio.picoscene")
        edit("project.from_scene", path="gems")
        assets = call("project.inspect")["assets"]
        music = next(a for a in assets if a["kind"] == "music")
        assert call("project.asset_read", id=music["id"])["value"].startswith(
            "Firefly|"
        )
        call("project.asset_read", True, id="missing")
        edit("play.project")
        for key in ["Return", "Right", "Right", "Right"]:
            state = call("play.input", key=key)
        assert "Score 1" in state["game"]["report"], state
        assert not call("play.stop")["playing"]
        shutil.copy(root / "examples/Audio/Firefly.mid", folder / "remove-test.mid")
        src = edit(
            "project.asset", operation="import", path="remove-test.mid", confirm=True
        )["path"]
        remove_file = dict(operation="removeSource", source=src)
        assert edit("project.asset", **remove_file, preview=True)["source"] == src
        call(
            "project.asset",
            True,
            revision=call("studio.status")["revision"],
            operation="removeSource",
            source="../remove-test.mid",
            confirm=True,
        )
        moved = edit("project.asset", **remove_file, confirm=True)
        assert not (folder / "gems" / src).exists()
        assert (folder / "gems" / moved["backup"]).read_bytes() == (
            folder / "remove-test.mid"
        ).read_bytes()
        opening = call("project.inspect")["openingRoom"]
        edit("project.create_level", name="Tiles copy", duplicate=True)
        duplicate = call("project.inspect")["currentRoom"]
        call(
            "project.remove_level",
            True,
            revision=call("studio.status")["revision"],
            room=duplicate,
            preview=True,
        )
        call(
            "project.remove_level",
            True,
            revision=call("studio.status")["revision"],
            room=opening,
            preview=True,
        )
        edit("project.open_level", room=opening)
        assert (
            edit("project.remove_level", room=duplicate, preview=True)["source"]
            == duplicate
        )
        removed = edit("project.remove_level", room=duplicate, confirm=True)
        assert (folder / "gems" / removed["backup"]).is_file() and not (
            folder / "gems" / duplicate
        ).exists()
        assert call("scene.inspect")["document"]["tiles"]
        call("world.inspect", True)
        old = folder / "legacy"
        old.mkdir()
        shutil.copy(folder / "Gem Audio.picoscene", old)
        original = old / "legacy.picoproject"
        original.write_text(
            json.dumps(dict(version=1, openingScene="Gem Audio.picoscene"))
        )
        saved = {p.name: p.read_bytes() for p in old.iterdir()}
        call("project.open", path="legacy/legacy.picoproject")
        assert not call("project.inspect")["sharedAssets"]
        edit("project.upgrade", path="upgraded")
        assert call("project.inspect")["sharedAssets"]
        assert {p.name: p.read_bytes() for p in old.iterdir()} == saved

        assert not call("studio.about")["deviceAccess"]
        call("build.devices", True)
        install = edit("build.install")
        assert not install["installed"] and not install["deviceAccess"]
        call(
            "build.install",
            True,
            confirm=True,
            digest=install["digest"],
            port="/dev/mock",
            revision=call("studio.status")["revision"],
        )
        out = folder / "packages"
        out.mkdir()
        profile = call("build.profile", name="Local", path="packages", confirm=True)
        assert profile["active"] == "Local" and Path(profile["profiles"]["Local"]).resolve() == out
        call("build.profile", True, name="Local", path="packages", confirm=True)
        package = Path(call("build.package", profile="Local")["path"])
        assert package.parent.resolve() == out and package.is_file()
        call("build.package", True, profile="Local")
        call("build.package", True, path="confused.zip", profile="Local")
        assert (
            "Local"
            in call("build.profile", name="Local", remove=True, preview=True)[
                "profiles"
            ]
        )
        assert (
            "Local"
            not in call("build.profile", name="Local", remove=True, confirm=True)[
                "profiles"
            ]
        )
        assert package.exists()
        edit("scene.new")
        articles = call("studio.help", query="MCP")["articles"]
        assert any(a["article"] == "51-mcp.html" for a in articles)
        assert "graph.list" in call("studio.help", article="51-mcp.html")["text"]
        for bad in [dict(toggle=True, open=True), dict(toggle=False), {}]:
            call("studio.panels", True, panel="assets", **bad)
        call("studio.panels", True, panel="unknown", toggle=True)
        call("studio.panels", panel="assets", open=False)
        for opened in (True, False):
            state = call("studio.panels", panel="addAsset", toggle=True)["panels"]
            assert state["assets"] == state["addAsset"] == opened
            assert (
                next(
                    c["checked"]
                    for c in call("studio.commands")["commands"]
                    if c["command"] == "Design › Add Asset"
                )
                == opened
            )
        for key in ("budget", "output"):
            opened = call("studio.panels", panel=key, open=True)
            assert opened["panels"][key] and opened["panels"]["tools"]
            assert (
                call("studio.panels", panel=key, open=True)["tools"] == opened["tools"]
            )
            assert not call("studio.panels", panel=key, toggle=True)["panels"]["tools"]
        state = call("studio.panels", panel="fx", toggle=True)["panels"]
        assert state["fx"] and state["audio"] and not state["music"]
        state = call("studio.panels", panel="music", toggle=True)["panels"]
        assert state["music"] and not state["fx"] and state["audio"]
        state = call("studio.panels", panel="arrange", open=True)["panels"]
        assert (
            state["arrange"]
            and state["audio"]
            and not any(state[k] for k in ("music", "fx", "midi"))
        )
        assert not call("studio.panels", panel="arrange", toggle=True)["panels"][
            "audio"
        ]
        assert call("studio.panels", panel="music", open=True)["panels"]["music"]
        assert not call("studio.panels", panel="music", toggle=True)["panels"]["audio"]
        state = call("studio.panels", panel="midi", toggle=True)["panels"]
        assert (
            state["audio"] and state["midi"] and not state["music"] and not state["fx"]
        )
        assert not call("studio.panels", panel="midi", toggle=True)["panels"]["audio"]
        state = call("studio.panels", panel="music", open=True)["panels"]
        assert state["music"] and not state["midi"]
        call("studio.panels", panel="audio", open=False)
        assert call("studio.panels", panel="audio", open=True)["panels"]["audio"]
        assert not call("studio.panels", panel="audio", open=False)["panels"]["audio"]
        # Saved layouts may differ from the catalog defaults.
        wheels = {p["context"]: p["defaults"] for p in call("studio.pie")["contexts"]}
        assert (
            "extrude" in wheels["asset-faces"] and "subdivide" in wheels["asset-faces"]
        )
        assert "bevel" in wheels["asset-edges"] and "bridge" in wheels["asset-edges"]
        assert "merge-vertices" in wheels["asset-vertices"]
        pie = call("studio.pie")["contexts"][0]
        changed_pie = dict(context=pie["context"], commands=pie["commands"][::-1])
        call("studio.pie", True, **changed_pie)
        call(
            "studio.pie",
            True,
            context=pie["context"],
            commands=pie["commands"][:1] * 2,
            confirm=True,
        )
        call("studio.pie", **changed_pie, preview=True)
        assert call("studio.pie")["contexts"][0] == pie
        call("studio.pie", **changed_pie, confirm=True)
        assert call("studio.pie")["contexts"][0]["commands"] == changed_pie["commands"]
        call(
            "studio.pie", context=pie["context"], commands=pie["commands"], confirm=True
        )
        call("studio.view", view="Split")
        assert (
            "Split preset"
            in call(
                "studio.layout", operation="save", name="Split preset", confirm=True
            )["layouts"]
        )
        call("studio.view", view="3D View")
        assert (
            call(
                "studio.layout", operation="restore", name="Split preset", confirm=True
            )["view"]
            == "Split"
        )
        assert (
            "Split preset"
            in call(
                "studio.layout", operation="remove", name="Split preset", preview=True
            )["layouts"]
        )
        assert (
            "Split preset"
            not in call(
                "studio.layout", operation="remove", name="Split preset", confirm=True
            )["layouts"]
        )
        call("studio.layout", operation="reset", confirm=True)

        models = folder / "models"
        models.mkdir()
        for base in [
            "house",
            "shop",
            "office",
            "garage",
            "warehouse",
            "road-flat-straight",
            "road-flat-bend",
            *["road-flat-hill-" + str(i) for i in range(4)],
        ]:
            (models / (base + ".sprite3d")).write_bytes(
                struct.pack("<9fHBB", 0, 0, 0, 1, 0, 0, 0, 1, 0, 0xFFFF, 0, 0)
            )
        assert len(edit("city.import", path="models", preview=True)["assets"]) >= 8
        assert len(call("city.inspect")["missing"]) == 8
        edit("city.import", path="models")
        assert not call("city.inspect")["missing"]
        assert edit("city.full", preview=True)["objects"] > 220
        call("city.full", True, revision=call("studio.status")["revision"])
        road = dict(kind="road", col=0, row=0, axis="X", choice=1)
        # Grading uses the rotated footprint, protects locks and reports the
        # exact same changed samples in preview and on commit.
        surface = edit("terrain.generate", settings=dict(cells=32, preset=0))
        land_id = surface["id"]
        edit("object.update", id=land_id, properties=dict(x=42, yaw=45))
        original = surface["terrain"]["heights"]
        call("scene.select", id=land_id)
        edit("scene.visibility", operation="lock")
        for preview in (True, False):
            result = call("city.place", True, **road, preview=preview,
                          revision=call("studio.status")["revision"])
            assert "locked terrain" in result["error"]
        edit("scene.visibility", operation="unlockAll")
        plan = edit("city.place", **road, preview=True)["terrainChanges"]
        assert call("terrain.inspect", id=land_id)["terrain"]["heights"] == original
        assert edit("city.place", **road)["terrainChanges"] == plan
        graded = call("terrain.inspect", id=land_id)["terrain"]["heights"]
        changed = sum(a != b for a, b in zip(original, graded))
        assert plan[0]["id"] == land_id and plan[0]["samples"] == changed
        assert changed > 0 and graded[544] == 0
        assert graded[26*33+26] == original[26*33+26] > 0
        revision = call("studio.status")["revision"]
        for preview in (True, False):
            result = call("terrain.sculpt", True, id=land_id, brush="Raise", x=42, z=0,
                          radius=2, revision=revision, preview=preview)
            assert "protect" in result["error"]
        assert call("studio.status")["revision"] == revision
        painted = edit("terrain.sculpt", id=land_id, brush="Paint", material=3,
                       x=42, z=22, radius=4)
        assert painted["terrain"]["heights"] == graded
        for _ in range(4):  # paint, road, transform, generate
            edit("studio.undo")
        assert not call("terrain.inspect")["surfaces"]
        assert edit("city.place", **road, preview=True)["added"] == 1
        assert not call("city.inspect")["placements"]
        rid = edit("city.place", **road)["id"]
        call("city.place", True, **road, revision=call("studio.status")["revision"])
        assert edit("city.place", **dict(road, id=rid, choice=2))["id"] == rid
        call("scene.new", True, revision=call("studio.status")["revision"])
        call("scene.copy", path="road.picoscene")
        edit("studio.undo")
        assert call("city.inspect")["placements"][0]["choice"] == 1
        edit("studio.undo")
        call("scene.open", path="road.picoscene")
        assert call("city.inspect")["placements"][0]["id"] == rid
        assert (
            edit("city.place", kind="lot", col=1, row=1, lot=1, choice=1)["added"] == 1
        )
        assert edit("city.place", kind="block", col=3, row=3)["added"] >= 4
        edit("studio.undo")
        assert len(call("city.inspect")["placements"]) == 2
        edit("studio.undo")
        assert edit("city.full", confirm=True)["objects"] == len(
            call("city.inspect")["placements"]
        )
        assert not edit("scene.save", path="city.picoscene")["modified"]
        assert Path(call("studio.status")["scene"]).resolve() == folder / "city.picoscene"
        city_header = dict(name="City", path="city-header")
        eager = edit("build.header", preview=True, **city_header)
        assert eager["active"] == eager["placed"] == 1939 and eager["streamRadius"] == 0
        nodes = [
            dict(type="trigger", op="start", x=0, y=0),
            dict(type="condition", op="always", input=0, x=222, y=0),
            dict(type="action", op="stream", value="24", input=1, x=444, y=0),
        ]
        edit("graph.apply", nodes=nodes)
        preview = edit("build.header", preview=True, **city_header)
        assert not (folder / "city-header").exists()
        assert (
            0 < preview["active"] < 30
            and preview["placed"] == 1939
            and preview["streamRadius"] == 24
        )
        result = edit("build.header", **city_header)
        assert (
            result["active"] == preview["active"]
            and "StreamLevel" in Path(result["path"]).read_text()
        )
        live = call("play.start")
        assert (live["active"], live["placed"]) == (
            preview["active"],
            preview["placed"],
        )
        call("play.stop")
        edit("studio.undo")
        assert (
            edit("build.header", preview=True, path="unchanged", name="City")[
                "streamRadius"
            ]
            == 0
        )
        print("Workspace, packaging and city workflows passed", flush=True)

        design = call("project.create", path="design", example="room")
        call("tiles.inspect", True)
        buttons = [dict(label="Resume", signal="-"), dict(label="Buy", signal="buy")]
        panel = edit(
            "hud.edit",
            layers=[
                dict(
                    kind="panel",
                    type="shop",
                    title="Trade",
                    trigger="interact",
                    buttons=buttons,
                )
            ],
        )["layers"][-1]
        assert panel["buttons"] == buttons and panel["trigger"] == "interact"
        call(
            "hud.edit",
            True,
            revision=call("studio.status")["revision"],
            layers=[dict(nodeId=panel["nodeId"], buttons=[dict(label="a|b")])],
        )
        patch = edit(
            "hud.edit",
            layers=[dict(nodeId=panel["nodeId"], title="Shop", portrait="2" * 64)],
        )["layers"][-1]
        assert patch == dict(panel, title="Shop", portrait="2" * 64)
        edit("studio.undo")
        edit("studio.undo")
        call("play.focus", True, enabled=True)
        call("play.start", mode="debug")
        assert call("play.focus", enabled=True)["enabled"]
        assert not call("play.focus", enabled=False)["enabled"]
        call("play.stop")
        call("play.start", mode="separate")
        call("play.stop")
        ports = call("midi.ports")
        assert ports["preferredInput"] == ports["availableInput"] == "virtual"
        call("midi.ports", True, remember="virtual")
        call("midi.ports", True, remember="unknown", confirm=True)
        assert (
            call("midi.ports", remember="virtual", confirm=True)["preferredInput"]
            == "virtual"
        )
        assert ports["backend"] and all(
            isinstance(ports[k], list) for k in ("inputs", "outputs")
        )

        def settings_command():
            return next(
                c
                for c in call("studio.commands")["commands"]
                if c["command"] == "Options › Editor Settings…"
            )

        command = settings_command()
        assert command["editable"]
        new_key = "Ctrl+Alt+Shift+7"
        cid = command["id"]
        stable = command["commandId"]
        assert (
            call("studio.commands", commandId=stable, shortcut=new_key, preview=True)[
                "id"
            ]
            == cid
        )
        call(
            "studio.commands",
            True,
            commandId=stable,
            id=cid + 1,
            shortcut=new_key,
            preview=True,
        )
        call(
            "studio.commands", True, commandId="unknown", shortcut=new_key, preview=True
        )
        call("studio.commands", True, id=cid, shortcut=new_key)
        call("studio.commands", True, id=cid, shortcut="Ctrl+S", preview=True)
        call("studio.commands", True, id=cid, shortcut="invalid", confirm=True)
        assert (
            call("studio.commands", id=cid, shortcut=new_key, preview=True)["shortcuts"]
            == new_key
        )
        assert settings_command() == command
        call("studio.commands", id=cid, shortcut=new_key, confirm=True)
        assert settings_command()["shortcuts"] == new_key
        call("studio.commands", id=cid, reset=True, confirm=True)
        assert settings_command() == command
        preferences = call("studio.settings")
        flags = preferences["settings"]
        assert {
            "theme",
            "grid2D",
            "grid3D",
            "renderer",
            "liveNodes",
            "expandPlay",
            "autoCheck",
            "previewLinkedChanges",
            "relinkItems",
        } <= flags.keys()
        changed = {
            key: not flags[key]
            for key in ("grid2D", "grid3D", "expandPlay", "liveNodes")
        }
        assert preferences["defaults"]["midiGrid"] == "1/16" and preferences["ranges"][
            "midiVelocity"
        ] == [1, 127]
        assert preferences["capabilities"]["mcpMode"] == "--mcp"
        assert preferences["capabilities"]["tracker"] == any(
            t["name"] == "tracker.read" for t in tools
        )
        assert preferences["choices"]["musicChip"] == preferences["choices"]["fxChip"]
        changed.update(
            musicChip="nes",
            fxChip="dmg",
            monitorKeys=False,
            previewEdits=False,
            midiGrid="1/8",
            midiVoice="arp",
            midiVelocity=87,
            snapLayers=True,
            welcome=not flags["welcome"],
            ribbonMode="Compact",
        )
        for bad in [
            dict(renderer="not a renderer"),
            dict(midiVelocity=128),
            dict(midiVelocity=0),
            dict(midiVelocity=2.5),
            dict(midiGrid="1/3"),
            dict(midiVoice="full"),
            dict(musicChip="unknown"),
            dict(mcpMode="--mcp-device"),
            dict(blenderPath="/tmp/tool"),
        ]:
            call("studio.settings", True, settings=dict(changed, **bad), confirm=True)
        assert call("studio.settings")["settings"] == flags
        call("studio.settings", True, settings=changed)
        assert (
            call("studio.settings", settings=changed, preview=True)["settings"][
                "grid3D"
            ]
            != flags["grid3D"]
        )
        assert call("studio.settings")["settings"] == flags
        applied = call("studio.settings", settings=changed, confirm=True)["settings"]
        assert all(applied[k] == v for k, v in changed.items())
        assert call("studio.layout")["ribbon"]["mode"] == 1
        assert call("studio.welcome")["showOnStartup"] == changed["welcome"]
        call("studio.settings", settings={k: flags[k] for k in changed}, confirm=True)
        assert call("studio.settings")["settings"] == flags
        for view in ["Quad View", "2D Layout", "Split", "3D View"]:
            assert call("studio.view", view=view)["view"] == view
        view = call("studio.view")
        assert set(view["motions"]) == {"orbit", "pan", "zoom", "dolly"}
        camera = view["camera"]
        assert call("studio.view", motion="orbit", dx=20, preview=True)["camera"] == camera
        call("studio.view", True, motion="zoom", dx=5)
        call("studio.view", True, target="missing", motion="pan", dx=5)
        call("studio.view", True, motion="spin", dy=10)
        assert call("studio.view")["camera"] == camera
        orbit = call("studio.view", motion="orbit", dx=20)["camera"]
        assert orbit["heading"] != camera["heading"]
        pan = call("studio.view", motion="pan", dx=30)["camera"]
        assert pan["eye"] != orbit["eye"] and pan["heading"] == orbit["heading"]
        dolly = call("studio.view", motion="dolly", dy=-10)["camera"]
        assert dolly["eye"] != pan["eye"] and dolly["distance"] == camera["distance"]
        assert call("studio.view", motion="zoom", dy=-10)["camera"]["distance"] < camera["distance"]
        catalog = call("asset.generators")
        assert {"Extrude", "Inset", "Bevel", "Mirror"} <= set(catalog["meshOperations"])
        assert (
            edit("asset.generate", name="Blank", recipe={}, preview=True)["triangles"]
            == 0
        )
        assert "Box" in catalog["primitives"]
        create = dict(
            primitive="Box", size=1.0, name="Shape", preview=True, geometry=True
        )
        box = edit("asset.edit", **create)
        assert box["triangles"] == 12 and len(box["faces"]) == 12
        assert {"markSeam", "unwrap", "autoUnwrap", "pack", "relax"} <= set(catalog["uvOperations"])
        revision = call("studio.status")["revision"]
        net = edit("asset.edit", **create, uv=dict(op="autoUnwrap", whole=True))
        assert len(net["uv"]["islands"]) == 1 and len(net["uv"]["seams"]) == 14
        assert net["uv"]["overlap"] == [] and net["uv"]["outside"] == []
        assert call("studio.status")["revision"] == revision
        for spec in (dict(op="unwrap", whole=True), dict(op="markSeam", edges=[36]),
                     dict(op="pack"), dict(op="autoUnwrap", whole=True, margin=-1)):
            call("asset.edit", True, **create, uv=spec, revision=revision)
        saved_net = edit("asset.edit", **dict(create, name="UV cube", preview=False),
                         uv=dict(op="autoUnwrap", whole=True, sharp=True))
        inspected = call("asset.inspect", asset=saved_net["asset"], uv=True, outline=True)
        assert inspected["outlinePNG"].startswith("iVBORw0KGgo")
        restored = inspected["uv"]
        assert len(restored["islands"]) == 6 and restored["seams"] == saved_net["uv"]["seams"]
        assert restored["uv"] == saved_net["uv"]["uv"]
        face = [0, box["faces"][0]["mate"]]
        raised_box = dict(create, operation="Extrude", faces=face, amount=0.2)
        preview_box = edit("asset.edit", **raised_box)
        assert preview_box["triangles"] == 20
        assert preview_box["faces"][0]["vertices"] != box["faces"][0]["vertices"]
        assert edit("asset.edit", **create) == box
        for bad in (
            dict(primitive="Unknown"),
            dict(size=0),
            dict(asset="crate"),
            dict(operation="Bevel"),
        ):
            call(
                "asset.edit",
                True,
                revision=call("studio.status")["revision"],
                **dict(create, **bad),
            )
        actual_box = edit("asset.edit", **dict(raised_box, preview=False))
        assert (
            actual_box["asset"] == preview_box["asset"]
            and actual_box["faces"] == preview_box["faces"]
        )
        base = call("asset.inspect", asset="crate")
        mesh = dict(
            asset="crate", name="Raised", operation="Extrude", faces=[0], preview=True
        )
        assert edit("asset.edit", **mesh)["triangles"] == base["triangles"] + 6
        assert (
            edit("asset.edit", **dict(mesh, operation="Inset"))["triangles"]
            == base["triangles"] + 6
        )
        assert (
            edit(
                "asset.edit",
                asset="crate",
                name="Trim",
                operation="Bevel",
                edges=[0],
                preview=True,
            )["triangles"]
            > base["triangles"]
        )
        assert (
            edit(
                "asset.edit",
                asset="crate",
                name="Empty",
                operation="Delete",
                preview=True,
            )["triangles"]
            == 0
        )
        for bad in (
            dict(operation="Bad"),
            dict(edges=[1]),
            dict(axis=3),
            dict(amount=0),
            dict(faces=[-1]),
        ):
            call(
                "asset.edit",
                True,
                revision=call("studio.status")["revision"],
                **dict(mesh, **bad),
            )
        raised = edit("asset.edit", **dict(mesh, preview=False))
        assert (
            call("asset.inspect", asset=raised["asset"])["triangles"]
            == base["triangles"] + 6
        )
        assert call("asset.inspect", asset="crate")["triangles"] == base["triangles"]
        generators = catalog["generators"]
        fields = next(g["fields"] for g in generators if g["kind"] == "Tree")
        assert fields["height"]["step"] == 0.01 and fields["tiers"]["step"] == 1
        assert catalog["commonFields"]["seed"]["max"] == 999999
        assert catalog["commonFields"]["count"]["max"] == catalog["maxCount"] == 24
        assert catalog["commonFields"]["batchSeed"]["default"] == 42
        assert (
            next(f["step"] for f in catalog["componentFields"] if f["key"] == "x")
            == 0.01
        )
        assert {
            "Tree",
            "Rock",
            "Building",
            "Tower",
            "Chair",
            "Candle",
            "Arch",
            "Peasant",
            "Sword",
            "Aircraft",
            "Console",
            "Fence",
            "Custom",
        } <= {g["kind"] for g in generators}
        assert len(generators) >= 55
        parts = [
            dict(op="create"),
            dict(
                op="add",
                source="Lantern",
                parent=1,
                values=dict(x=1.5, copies=2, spacing=2, expose=["copies", "spacing"]),
            ),
        ]
        assembly = edit(
            "asset.generate",
            name="Grove",
            recipe=generators[0]["recipe"],
            commands=parts,
            style=1,
            preview=True,
        )
        assert (
            assembly["exposed"]["part2.copies"]["value"] == 2
            and assembly["recipe"]["style"] == 1
        )
        unmapped = edit(
            "asset.generate",
            name="Unmapped",
            recipe=dict(generators[0]["recipe"], uv=False, locks=["seed"]),
            commands=[dict(op="create")],
            preview=True,
        )["recipe"]
        assert unmapped["uv"] is False and unmapped["locks"] == ["seed"]
        for cmd in [
            dict(op="create"),
            dict(op="edit", index=2, parent=0),
            dict(op="edit", index=2, values={}),
            dict(op="remove", index=2, values=dict(x=1)),
            dict(op="add", source="Box", values=dict(parent=2)),
            dict(op="remove", index=1),
            dict(op="edit", index=1, values={"parent": 2}),
            dict(op="add", source="Custom"),
            dict(op="edit", index=2, values=dict(copies=999)),
        ]:
            call(
                "asset.generate",
                True,
                name="Bad",
                recipe=assembly["recipe"],
                commands=[cmd],
                revision=call("studio.status")["revision"],
                preview=True,
            )
        assert (
            edit(
                "asset.generate", name="Grove", recipe=assembly["recipe"], preview=True
            )["asset"]
            == assembly["asset"]
        )
        for g in generators:
            assert (
                edit(
                    "asset.generate", name=g["kind"], recipe=g["recipe"], preview=True
                )["triangles"]
                > 0
            )
        recipe = next(g["recipe"] for g in generators if g["kind"] == "Tree")

        def fit(r, reject=False, **options):
            return call(
                "asset.generate",
                reject,
                revision=call("studio.status")["revision"],
                name="Budget test",
                recipe=r,
                preview=True,
                **options,
            )

        precise = fit(dict(recipe, height=2.76, ranges={"height": [2, 4.5]}))
        assert precise["recipe"]["height"] == 2.76 and precise["recipe"]["ranges"][
            "height"
        ] == [2, 4.5]
        fit(dict(recipe, height=fields["height"]["max"] + 0.01), reject=True)
        trimmed = fit(recipe, profile="Minimal")
        assert trimmed["recipe"]["tiers"] == 2 and not trimmed["budget"]["overTarget"]
        for limit in [dict(locks=["tiers"]), dict(ranges={"tiers": [3, 5]})]:
            fixed = fit(dict(recipe, **limit), profile="Minimal")
            assert fixed["budget"]["overTarget"] and fixed["recipe"]["tiers"] == 3
        fit(recipe, profile="invalid", reject=True)
        fit(recipe, bakeBillboard=True, walk=True, reject=True)
        guard = next(g["recipe"] for g in generators if g["kind"] == "Guard")
        before_assets = call("asset.list")["assets"]
        board = fit(guard, bakeBillboard=True, walk=True, directions=4)
        # Preview must not change the library, even if a prior run saved it.
        assert (
            board["budget"]["sheetBytes"] == 2328
            and call("asset.list")["assets"] == before_assets
        )
        walking = dict(recipe=guard, mode="walk", count=8)
        poses = call("sprite.compose", source=walking)
        assert (
            len(poses["frames"]) == 16
            and poses["png"] != call("sprite.compose", source=walking, frame=8)["png"]
        )
        call("sprite.compose", True, source=dict(walking, count=7))
        recipe["seed"] = 72
        constrained = dict(recipe, locks=["seed", "tiers"], ranges={"height": [2, 3]})
        batch = dict(
            name="Forest",
            recipe=constrained,
            count=8,
            mode="all",
            batchSeed=7,
            preview=True,
        )
        variants = edit("asset.generate", **batch)["variations"]
        assert (
            len(variants) == 8
            and edit("asset.generate", **batch)["variations"] == variants
        )
        assert all(
            v["recipe"]["seed"] == 72
            and 2 <= v["recipe"]["height"] <= 3
            and v["recipe"]["tiers"] == recipe["tiers"]
            for v in variants
        )
        for bad in [
            dict(count=25),
            dict(batchSeed=-2),
            dict(preview=False),
            dict(mode="bad"),
            dict(recipe=dict(recipe, locks=["invalid"])),
            dict(recipe=dict(recipe, ranges={"height": [5, 1]})),
        ]:
            call(
                "asset.generate",
                True,
                revision=call("studio.status")["revision"],
                **dict(batch, **bad),
            )
        call(
            "asset.generate",
            True,
            name="Bad",
            recipe=dict(recipe, tiers=22),
            revision=call("studio.status")["revision"],
        )
        before_assets = call("asset.list")["assets"]
        tree = edit("asset.generate", name="Pine", recipe=recipe, preview=True)["asset"]
        assert call("asset.list")["assets"] == before_assets
        assert (
            edit("asset.generate", name="Pine", recipe=recipe, saveToLibrary=True)[
                "asset"
            ]
            == tree
        )
        edit(
            "asset.organize", asset=tree, category="Grove", favorite=True, confirm=True
        )
        model = call("asset.inspect", asset=tree, geometry=True)
        assert (
            model["category"] == "Grove"
            and model["favorite"]
            and model["recipe"] == recipe
        )
        motion = deepcopy(model["animation"])
        pose = deepcopy(motion["poses"][0])
        pose[0][0] = 1
        motion["poses"].append(pose)
        motion["fps"] = 6
        moving = edit("asset.edit", asset=tree, name="Moving", animation=motion)
        assert moving["animated"]
        animation = {"asset": moving["asset"], "mode": "poses", "size": 48}
        first = call("sprite.compose", source=animation)
        second = call("sprite.compose", source=animation, frame=1)
        assert len(first["frames"]) == 2 and first["png"] != second["png"]
        directions = dict(animation, mode="directions", count=8)
        full = call("sprite.compose", source=directions, frame=8)
        assert (
            len(full["frames"]) == 16
            and full["png"] != call("sprite.compose", source=directions)["png"]
        )
        assert (
            call("sprite.compose", source=dict(directions, first=1))["png"]
            == full["png"]
        )
        assert (
            call("asset.inspect", asset=moving["asset"])["animation"]["poses"]
            == motion["poses"]
        )
        packed = {
            "name": "Triangle",
            "mesh": base64.b64encode(
                struct.pack("<9fHBB", 0, 0, 0, 1, 0, 0, 0, 1, 0, 0xFFFF, 0, 0)
            ).decode(),
            "uv": "",
            "texture": "",
        }
        assert (
            call(
                "sprite.compose", source={"model": packed, "front": 1, "mode": "still"}
            )["width"]
            == 32
        )
        call("sprite.compose", True, source={"model": {}})
        extra = deepcopy(motion)
        extra["parts"] += [
            dict(extra["parts"][0], parent=0, name="Arm"),
            dict(extra["parts"][0], parent=1, name="Hand"),
        ]
        extra["owners"] = "0102" + extra["owners"][4:]
        for frame in extra["poses"]:
            frame.extend([frame[0], frame[0]])
        reduced = edit(
            "asset.edit",
            asset=tree,
            name="Reduced",
            animation=extra,
            removePart=1,
            preview=True,
        )["animation"]
        assert (
            reduced["owners"].startswith("0001") and reduced["parts"][1]["parent"] == 0
        )
        assert all(len(frame) == 2 for frame in reduced["poses"])
        call(
            "asset.edit",
            True,
            asset=tree,
            name="Bad",
            removePart=0,
            revision=call("studio.status")["revision"],
        )
        shifted = call("asset.inspect", asset=moving["asset"], pose=1)
        assert (
            abs(
                shifted["faces"][0]["vertices"][0][0]
                - model["faces"][0]["vertices"][0][0]
                - 1
            )
            < 0.0001
        )
        pose[0][6] = 0
        call(
            "asset.edit",
            True,
            asset=tree,
            name="Bad",
            animation=motion,
            revision=call("studio.status")["revision"],
        )
        billboard = edit(
            "asset.edit", asset=moving["asset"], name="Baked", bakeBillboard=True
        )
        assert call("asset.inspect", asset=billboard["asset"])["poses"] == 2
        texture = dict(
            width=64,
            height=64,
            fill="#ffffff",
            rects=[dict(x=0, y=0, width=1, height=1, color="#ff0000")],
        )
        painted = edit(
            "asset.edit", asset=tree, name="Textured", texture=texture, projectUV=-1
        )
        textured = call(
            "asset.inspect", asset=painted["asset"], texture=True, geometry=True
        )
        assert (
            textured["texture"]["rgb565le"].startswith("00f8ffff")
            and len(textured["faces"][0]["uv"]) == 3
        )
        texture["rects"][0]["x"] = 64
        call(
            "asset.edit",
            True,
            asset=tree,
            name="Bad",
            texture=texture,
            revision=call("studio.status")["revision"],
        )
        edit("scene.place", asset=painted["asset"], x=3, z=2)
        selected = call("scene.objects")["objects"][-1]
        call("scene.select", id=selected["id"])
        assert edit("scene.remove", preview=True)["count"] == 1
        edit("scene.remove")
        assert selected["id"] not in [o["id"] for o in call("scene.objects")["objects"]]
        edit("studio.undo")
        header = dict(name="PineScene", path="header")
        edit("build.header", **header, preview=True)
        assert not (folder / "header").exists()
        assert Path(edit("build.header", **header)["path"]).is_file()
        assert list((folder / "header").rglob("*.rgb565"))
        call("build.header", True, **header, revision=call("studio.status")["revision"])
        edit("studio.undo")
        edit("scene.place", asset=tree, x=3, z=2)
        pine = call("scene.objects")["objects"][-1]["id"]
        report = call("build.budget")["rooms"][0]
        static = report["staticGeometry"]
        assert static["sourceTriangles"] > 0 and not static["approximate"]
        assert static["directoryBytes"] >= 32 * static["partitions"] > 0
        assert (
            report["peakBytes"] >= static["directoryBytes"] + static["cacheLimitBytes"]
        )
        assert (
            report["beforeImportBytes"]
            == report["peakBytes"] + report["playerAllowanceBytes"]
        )
        assert any(
            str(static["partitions"]) + " partitions" in line
            for line in call("build.check")["runtime"]
        )
        edit("scene.duplicate")
        pine2 = call("scene.objects")["objects"][-1]["id"]
        assert pine2 != pine
        paint = dict(
            asset=tree, id=pine, name="Painted Pine", faces=[0], color="#268058"
        )
        call(
            "asset.edit",
            True,
            revision=call("studio.status")["revision"],
            **dict(paint, faces=[-1]),
        )
        preview = edit("asset.edit", **paint, preview=True)
        assert (
            preview["affected"] == [pine]
            and preview["asset"] not in call("asset.list")["assets"]
        )
        assert len(edit("asset.edit", **paint, all=True, preview=True)["affected"]) == 2
        scaled = edit(
            "asset.edit",
            asset=tree,
            name="Small Pine",
            scale=[0.8, 0.8, 0.8],
            offset=[1, 0, 0],
        )
        assert (
            call("asset.inspect", asset=scaled["asset"], geometry=True)["faces"]
            != model["faces"]
        )
        assert (
            call("asset.inspect", asset=tree, geometry=True)["faces"] == model["faces"]
        )
        painted = edit("asset.edit", **paint)["asset"]
        assert call("object.inspect", id=pine)["asset"] == painted
        assert call("object.inspect", id=pine2)["asset"] == tree
        faces = call("asset.inspect", asset=painted, geometry=True)["faces"]
        assert (
            faces[0]["color"] != model["faces"][0]["color"]
            and faces[1:] == model["faces"][1:]
        )
        edit("studio.undo")
        assert call("object.inspect", id=pine)["asset"] == tree
        edit("studio.redo")
        print(
            "Preferences, view modes, generators, library and mesh edits passed",
            flush=True,
        )

        swap = dict(id=pine, properties={"asset": tree})
        assert edit("object.update", preview=True, **swap)["asset"] == tree
        assert call("object.inspect", id=pine)["asset"] == painted
        call(
            "object.update",
            True,
            revision=call("studio.status")["revision"],
            id=pine,
            properties={"asset": "missing-model"},
        )
        assert edit("object.update", **swap)["asset"] == tree
        edit("studio.undo")
        assert call("object.inspect", id=pine)["asset"] == painted
        call(
            "object.event",
            True,
            revision=call("studio.status")["revision"],
            id=pine,
            event={"trigger": "touch", "give": "X" * 29},
        )
        props = dict(
            name="Token pine",
            tags="forest, pickup",
            layer="Grove",
            yaw=45,
            scale=[1.1, 1.2, 1.1],
            ground=True,
        )
        orig = call("object.inspect", id=pine)
        edit("object.update", id=pine, properties=props, preview=True)
        assert call("object.inspect", id=pine) == orig
        call(
            "object.update",
            True,
            revision=orig["revision"],
            id=pine,
            properties={"scale": [1, 0, 1]},
        )
        assert edit("object.update", id=pine, properties=props)["yaw"] == 45
        event = dict(trigger="touch", give="Token", once=True)
        edit("object.event", id=pine, event=event, preview=True)
        assert not call("object.inspect", id=pine)["event"]["trigger"]
        edit("object.event", id=pine, event=event)
        edit("object.event", id=pine2, event=dict(trigger="interact", required="Token"))
        rename = edit("object.event", id=pine, event=dict(give="Badge"), preview=True)
        assert [p["id"] for p in rename["relinked"]] == [pine2]
        assert call("object.inspect", id=pine2)["event"]["required"] == "Token"
        call(
            "object.update",
            True,
            id=pine,
            properties={"removeComponent": "interaction"},
            revision=rename["revision"],
        )
        remove_event = dict(id=pine2, properties={"removeComponent": "interaction"})
        assert edit("object.update", preview=True, **remove_event)["preview"]
        assert call("object.inspect", id=pine2)["event"]["trigger"] == "interact"
        edit("object.update", **remove_event)
        assert not call("object.inspect", id=pine2)["event"]["trigger"]
        edit("studio.undo")
        edit("object.event", id=pine, event=dict(give="Badge"))
        assert call("object.inspect", id=pine2)["event"]["required"] == "Badge"
        edit("studio.undo")
        assert call("object.inspect", id=pine2)["event"]["required"] == "Token"
        edit("studio.undo")
        call(
            "object.event",
            True,
            id=pine,
            event=dict(openTarget=pine),
            revision=call("studio.status")["revision"],
        )
        call("scene.select", id=pine, also=[pine2])
        assert edit("object.copy_behavior", preview=True)["affected"] == [pine2]
        call("object.copy_behavior", True, revision=call("studio.status")["revision"])
        position = call("studio.history")["position"]
        edit("object.copy_behavior", confirm=True)
        assert call("studio.history")["position"] == position + 1
        copied = call("object.inspect", id=pine2)["event"]
        assert (
            copied["give"] == "Token"
            and copied["id"] != call("object.inspect", id=pine)["event"]["id"]
        )
        edit("studio.undo")
        assert not call("object.inspect", id=pine2)["event"]["trigger"]
        info = call("graph.list")
        assert len(info["catalog"]) == sum(
            len(info[key]) for key in ("triggers", "conditions", "actions")
        )
        by_op = {b["op"]: b for b in info["catalog"]}
        assert "contact" in by_op["sound"]["outcomes"] and by_op["allow"][
            "outcomes"
        ] == ["object"]
        assert (
            by_op["sound"]["family"] == "Sound FX"
            and by_op["message"]["default"] == "Ready!"
        )
        call(
            "graph.add_step",
            True,
            objectId=pine2,
            outcome="contact",
            op="allow",
            revision=info["revision"],
        )
        edit(
            "graph.add_step",
            objectId=pine2,
            outcome="contact",
            op="message",
            value="Here",
        )
        assembly = edit("object.behavior", id=pine2)["assembly"]
        assert (
            assembly["event"] == {} and assembly["rules"][-1][0] == "contact:" + pine2
        )
        assert (
            edit("object.behavior", id=pine, assembly=assembly, preview=True)["id"]
            == pine
        )
        assert call("object.inspect", id=pine)["event"]["trigger"]
        edit("object.behavior", id=pine, assembly=assembly, confirm=True)
        assert (
            edit("object.behavior", id=pine)["assembly"]["rules"][-1][0]
            == "contact:" + pine
        )
        edit("studio.undo")
        collectible = next(
            p["key"]
            for p in call("graph.presets")["behaviors"]
            if p["name"] == "Collectible"
        )
        call(
            "object.behavior",
            True,
            id=pine2,
            preset=collectible,
            revision=call("studio.status")["revision"],
        )
        edit("object.behavior", id=pine2, preset=collectible, confirm=True)
        assert edit("object.behavior", id=pine2)["assembly"]["rules"] == []
        edit("studio.undo")
        assert edit("object.behavior", id=pine2)["assembly"] == assembly
        edit("studio.undo")
        assert call("graph.list")["nodes"] == info["nodes"]
        create_fx = dict(objectId=pine, outcome="success", op="sound")
        preview = edit("graph.add_step", **create_fx, preview=True)
        assert (
            preview["nodes"][-1]["value"] == coin["clip"] == by_op["sound"]["default"]
        )
        assert call("graph.list")["nodes"] == info["nodes"]
        new_fx = edit("graph.add_step", **create_fx)["nodeId"]
        choices = call("graph.presets", nodeId=new_fx)
        assert choices["current"] == coin["clip"] and choices["type"] == "Sound FX"
        call(
            "graph.update_node",
            True,
            revision=choices["revision"],
            nodeId=new_fx,
            choice="Meadow",
        )
        edit("graph.update_node", nodeId=new_fx, choice="Jump")
        assert call("graph.presets", nodeId=new_fx)["current"].startswith("Jump|")
        edit("studio.undo")
        assert call("graph.presets", nodeId=new_fx)["current"] == coin["clip"]
        edit("studio.undo")
        assert call("graph.list")["nodes"] == info["nodes"]
        assert edit(
            "graph.add_step",
            objectId=pine,
            outcome="success",
            op="sound",
            value=coin["clip"],
            preview=True,
        )["valid"]
        step = edit(
            "graph.add_step",
            objectId=pine,
            outcome="success",
            op="sound",
            value=coin["clip"],
        )
        component = next(
            c
            for c in call("object.inspect", id=pine)["components"]
            if c["key"] == "success"
        )
        assert component["nodeId"] == step["nodeId"]
        removal = dict(id=pine, properties={"removeComponent": "success"})
        before_fx = call("graph.list")["nodes"]
        edit("object.update", preview=True, **removal)
        assert call("graph.list")["nodes"] == before_fx
        edit("object.update", **removal)
        assert not any(
            c["key"] == "success" for c in call("object.inspect", id=pine)["components"]
        )
        edit("studio.undo")
        assert call("graph.list")["nodes"] == before_fx
        edit("graph.update_node", nodeId=step["nodeId"], note="Reward")
        assert call("graph.list")["nodes"][-1]["note"] == "Reward"
        call(
            "object.event",
            True,
            id=pine,
            event={"trigger": ""},
            revision=call("studio.status")["revision"],
        )
        assembly = edit("object.behavior", id=pine)["assembly"]
        assert assembly["rules"][-1][0] == "success:" + pine
        edit(
            "object.behavior",
            id=pine2,
            assembly=assembly,
            inputs={"give": "Gold"},
            confirm=True,
        )
        assert call("object.inspect", id=pine2)["event"]["give"] == "Gold"
        assert call("graph.list")["rules"][-1][0] == "success:" + pine2
        edit("studio.undo")
        edit("object.copy_behavior", confirm=True)
        assert call("graph.list")["rules"][-1][0] == "success:" + pine2
        edit("studio.undo")
        edit("studio.undo")
        edit("studio.undo")
        assert call("graph.list")["rules"] == info["rules"]
        assert edit("scene.player", heading=90, eyeHeight=1.5)["heading"] == 90
        assert edit("scene.player", heading=0)["eyeHeight"] == 1.5
        print(
            "Object labels, transforms, interactions, copy behavior and player start passed",
            flush=True,
        )

        land = dict(preset=6, seed=42, cells=16)
        proposed = edit("terrain.generate", settings=land, preview=True)
        assert not call("terrain.inspect")["surfaces"]
        call(
            "terrain.generate",
            True,
            revision=proposed["revision"],
            settings=dict(cells=256),
        )
        surface = edit("terrain.generate", settings=land)
        assert proposed["terrain"] == surface["terrain"]
        tid = surface["id"]

        def terrain():
            return call("terrain.inspect", id=tid)["terrain"]

        stroke = dict(id=tid, brush="Raise", x=0, z=0, radius=7)
        call(
            "terrain.sculpt",
            True,
            revision=surface["revision"],
            **dict(stroke, brush="Bad"),
        )
        raised = edit("terrain.sculpt", **stroke, preview=True)["terrain"]
        assert (
            raised["heights"] != surface["terrain"]["heights"]
            and terrain() == surface["terrain"]
        )
        edit("terrain.sculpt", **stroke)
        assert terrain() == raised
        edit("terrain.sculpt", **dict(stroke, brush="Paint", material=5))
        assert 5 in terrain()["paint"]
        edit("studio.undo")
        assert terrain() == raised
        edit("terrain.generate", id=tid, settings=dict(seed=12))
        assert terrain()["seed"] == 12
        edit("studio.undo")
        assert terrain() == raised
        scatter = dict(id=tid, asset=tree, seed=28, count=5)
        before = call("scene.objects")["objects"]
        assert edit("terrain.scatter", **scatter, preview=True)["placed"] == 5
        assert call("scene.objects")["objects"] == before
        edit("terrain.scatter", **scatter)
        group = call("scene.objects")["objects"][-5:]
        edit("studio.undo")
        assert len(call("scene.objects")["objects"]) == len(before)
        edit("terrain.scatter", **scatter)
        assert call("scene.objects")["objects"][-5:] == group
        edit("studio.undo")
        name = "Pine meadow"
        call(
            "terrain.save",
            True,
            revision=call("studio.status")["revision"],
            id=tid,
            name=name,
        )
        chunk = dict(id=tid, name="Meadow section", column=0, row=0)
        proposed_chunk = edit("terrain.save", preview=True, **chunk)
        assert proposed_chunk["triangles"] == 128
        call("terrain.save", True, revision=proposed_chunk["revision"], **chunk)
        call("terrain.save", True, revision=proposed_chunk["revision"], preview=True,
             **dict(chunk, column=2))
        baked = edit("terrain.save", confirm=True, **chunk)
        assert baked["asset"] == proposed_chunk["asset"]
        assert call("asset.inspect", asset=baked["asset"])["type"] == "mesh"
        assert terrain() == raised
        edit("object.update", id=pine, properties=dict(x=1, z=0, y=8))
        snap = dict(ids=[pine], align=True)
        proposed_snap = edit("terrain.snap", **snap, preview=True)
        assert call("object.inspect", id=pine)["y"] == 8
        call("terrain.snap", True, ids=[pine, tid], revision=proposed_snap["revision"])
        assert edit("terrain.snap", **snap)["objects"] == proposed_snap["objects"]
        aligned = call("object.inspect", id=pine)
        assert aligned["y"] < 1 and (aligned["pitch"] or aligned["roll"])
        edit("studio.undo")
        assert call("object.inspect", id=pine)["y"] == 8
        edit("studio.undo")
        saved_land = edit("terrain.save", id=tid, name=name, confirm=True)["asset"]
        assert call("asset.inspect", asset=saved_land)["terrain"] == raised
        edit("scene.save", overwrite=True)
        call("project.open", path=design["project"])
        assert terrain() == raised
        assert edit("terrain.scatter", **scatter)["placed"] == 5
        assert call("scene.objects")["objects"][-5:] == group
        edit("studio.undo")
        prop = call("object.inspect", id=pine)
        assert (
            prop["name"] == "Token pine"
            and prop["event"]["give"] == "Token"
            and prop["asset"] == painted
        )
        print(
            "Terrain preview, painting, seeded scatter, Undo, library save and project round trip passed",
            flush=True,
        )

        call("project.create", path="prefab-test", example="room")
        assert "Project" not in coverage["gaps"]
        assert call("project.dashboard")["counts"]["Connected levels"] == 1
        props = call("scene.objects")["objects"]
        crate = next(o for o in props if o["asset"] == "crate")
        call("scene.select", id=crate["id"])
        part = "prefab-test/prefabs/Crate.picoprefab"
        edit("prefab.save", path=part)
        other = "prefab-test/prefabs/Alternate.picoprefab"
        edit("prefab.save", path=other)
        alternate = edit("prefab.insert", path=other, linked=True, preview=True)[
            "inserted"
        ][0]
        call("prefab.save", True, path=part, revision=call("studio.status")["revision"])
        assert (
            len(edit("prefab.insert", path=part, linked=True, preview=True)["inserted"])
            == 1
        )
        assert len(call("scene.objects")["objects"]) == len(props)
        edit("prefab.insert", path=part)
        assert not call("scene.objects")["objects"][-1]["prefabSource"]
        edit("studio.undo")
        call("scene.select", id=crate["id"])
        first = edit("prefab.insert", path=part, linked=True)["objects"][-1]
        second = edit("prefab.insert", path=part, linked=True)["objects"][-1]
        assert alternate["prefabSource"] != first["prefabSource"]
        assert first["prefabSource"] == second["prefabSource"] and first["prefabSource"]
        assert first["id"] != second["id"] and second["x"] == first["x"] + 2
        document = call("scene.inspect")["document"]
        document["objects"][-1]["scale"] = [1.5] * 3
        edit("scene.apply", document=document)
        call("scene.select", id=second["id"])
        affected = edit("prefab.update", operation="apply", preview=True)["affected"]
        assert affected == [first["id"], second["id"]]
        call(
            "prefab.update",
            True,
            operation="apply",
            revision=call("studio.status")["revision"],
        )
        assert call("scene.objects")["objects"][-2]["scale"] == first["scale"]
        assert "sx" in call("scene.objects")["objects"][-1]["prefabOverrides"]
        call(
            "prefab.update",
            True,
            operation="refresh",
            path=other,
            preview=True,
            revision=call("studio.status")["revision"],
        )
        edit("prefab.update", operation="apply", confirm=True)
        call("scene.select", id=second["id"])
        edit(
            "prefab.update", operation="refresh", path=part, property="sx", confirm=True
        )
        assert call("scene.objects")["objects"][-2]["scale"] == [
            first["scale"][0],
            1.5,
            1.5,
        ]
        edit("studio.undo")
        call("scene.select", id=second["id"])
        edit("prefab.update", operation="unlink", confirm=True)
        assert not call("scene.objects")["objects"][-1]["prefabSource"]
        edit("studio.undo")
        assert call("scene.objects")["objects"][-2]["scale"] == [1.5] * 3
        edit("studio.undo")
        call("scene.select", id=second["id"])
        assert edit("prefab.update", operation="revert", confirm=True)["affected"] == [
            second["id"]
        ]
        assert call("scene.objects")["objects"][-1]["scale"] == second["scale"]
        edit("scene.save", overwrite=True)
        print(
            "Independent and linked prefabs, propagation, preview, Undo and revert passed",
            flush=True,
        )

        # A project binding spans doors and copies. Pausing ends each active
        # action once, even when two physical keys were holding it.
        def input_rule(trigger, value, op, arg):
            i = len(call("graph.list")["nodes"])
            edit(
                "graph.append",
                nodes=[
                    dict(type="trigger", op=trigger, value=value, x=0, y=i * 90),
                    dict(type="condition", op="always", input=i, x=250, y=i * 90),
                    dict(type="action", op=op, value=arg, input=i + 1, x=520, y=i * 90),
                ],
            )

        mapping = {"Run": {"desktop": ["J", "Space"], "device": ["Delete"], "3": ["J"]}}
        for starter in ("tiles", "keydoor"):
            call("project.create", path="Controls" + starter, example=starter)
            edit("project.settings", settings={"inputs": mapping}, overwrite=True)
            if starter == "keydoor":
                input_rule("start", "", "give", "Brass Key")
            input_rule("pressed", "Run", "set", "running=1")
            input_rule("released", "Run", "set", "running=0")
            input_rule("released", "Run", "add", "ended=1")
            edit("scene.save", overwrite=True)
            if starter == "keydoor":
                edit("project.open_level", room="scenes/second.picoscene")
                input_rule("pressed", "Run", "add", "arrived=1")
                edit("scene.save", overwrite=True)
                edit("project.open_level", room="scenes/main.picoscene")
            edit("project.from_scene", path="Copy" + starter)
            assert call("project.inspect")["settings"]["inputs"] == mapping
            call("play.start")
            if starter == "tiles":
                call("play.input", key="Enter")
            for key in ("J", "Space"):
                call("play.input", key=key, mode="press")
            assert call("play.inspect")["state"]["counters"]["running"] == 1
            call("play.pause")
            for key in ("J", "Space"):
                call("play.input", key=key, mode="release")
            call("play.start")
            counts = call("play.inspect")["state"]["counters"]
            assert counts["running"] == 0 and counts["ended"] == 1, counts
            if starter == "keydoor":
                call("play.input", key="E")
                call("play.input", key="J")
                assert call("play.inspect")["state"]["counters"]["arrived"] == 1
            call("play.stop")
        print("Door transitions, project copies and pause releases passed", flush=True)

        tower = json.loads(
            (root / "examples/Beacon Run - Harbor/scenes/Tower.picoscene").read_text()
        )
        key = tower["objects"][1]["objectId"]
        tower["rules"] = []
        tower["objects"][0].pop("event", None)
        f = Path(work) / "Sequence.picoscene"
        f.write_text(json.dumps(tower))
        call("scene.open", path=f.name)
        seq = dict(
            name="Tower",
            duration=1500,
            frames=[
                [0, "camera", 0, 0, 1.4, 0, 1],
                [1500, "camera", 1, 0, 2, 0, 1],
                [0, key, 0, 0, 0, 0, 1],
                [1500, key, 0, 0, 1, 0, 1],
                [750, "sound", "Bell|120|880"],
                [750, "message", "Beacon lit"],
            ],
        )
        nodes = [
            dict(type="trigger", op="start"),
            dict(type="action", op="cutscene", sequence=seq, input=0),
            dict(type="trigger", op="signal", value="TowerDone"),
            dict(type="action", op="add", value="done=1", input=2),
        ]
        # Same first Game starts rule as Gameplay → Cutscene Editor.
        initial = call("graph.list")["nodes"]
        first = [nodes[0], dict(nodes[1], input=len(initial))]
        assert (
            edit("graph.append", nodes=first, preview=True)["nodes"][-1]["sequence"]
            == seq
        )
        assert call("graph.list")["nodes"] == initial
        edit("graph.append", nodes=first)
        node = call("graph.list")["nodes"][-1]
        assert node["sequence"] == seq
        call("graph.open_editor", True, nodeId="missing")
        assert edit("graph.open_editor", nodeId=node["nodeId"])["queued"]
        for _ in range(20):
            dock = call("studio.panels")
            if dock["panels"]["cutscene"]:
                break
            time.sleep(0.025)
        assert dock["panels"]["cutscene"] and not dock["panels"]["nodes"]
        assert (
            dock["cutscene"]["nodeId"] == node["nodeId"]
            and not dock["cutscene"]["pending"]
        )
        scene_camera = call("studio.view")["camera"]
        path_camera = call("studio.view", target="path")["camera"]
        turned = call("studio.view", target="path", motion="orbit", dx=30)["camera"]
        assert turned["heading"] != path_camera["heading"]
        assert call("studio.view")["camera"] == scene_camera
        assert not call("studio.panels")["cutscene"]["pending"]
        assert not call("studio.panels", panel="cutscene", toggle=True)["panels"][
            "cutscene"
        ]
        assert (
            call("studio.panels", panel="cutscene", open=True)["cutscene"]["name"]
            == "Tower"
        )
        assert call("studio.view", target="path")["camera"] == turned
        assert not call("studio.panels", panel="cutscene", open=False)["panels"][
            "cutscene"
        ]
        edit("studio.undo")
        assert call("graph.list")["nodes"] == initial
        edit("graph.apply", nodes=nodes)
        assert call("graph.list")["nodes"][1]["sequence"] == seq
        edit(
            "graph.update_node",
            index=1,
            sequence=dict(seq, duration=2000),
            preview=True,
        )
        assert call("graph.list")["nodes"][1]["sequence"] == seq
        call(
            "graph.update_node",
            True,
            revision=call("studio.status")["revision"],
            index=1,
            sequence=dict(seq, duration=500),
        )
        edit("graph.update_node", index=1, sequence=dict(seq, duration=2000))
        edit("studio.undo")
        edit("scene.save", overwrite=True)
        call("scene.open", path=f.name)
        assert call("graph.list")["nodes"][1]["sequence"] == seq
        # Editable clip sources are shared by identity. The runtime sees only baked poses.
        camera = dict(
            name="Pan",
            duration=750,
            frames=[
                [0, "camera", 0, 0, 1.4, 0, 1, [[0, 0, 0], [0.25, 1, 0]]],
                [750, "camera", 1, 0, 2, 0, 1],
            ],
        )
        timeline = dict(
            name="Tower",
            duration=1500,
            sources={"pan": camera},
            clips=[dict(source="pan", start=0), dict(source="pan", start=750)],
        )
        preview = edit("graph.update_node", index=1, sequence=timeline, preview=True)
        baked = preview["nodes"][1]["sequence"]["frames"]
        assert any(f[3] > 0 for f in baked) and all(len(f) == 7 for f in baked)
        assert call("graph.list")["nodes"][1]["sequence"] == seq
        # Compound motion, look-at, loops and a baked dialogue cue use the same path.
        compound = deepcopy(camera)
        compound["frames"] += [
            [0, key, 0, 0, 0, 0, 1],
            [750, key, 2, 0, 0, 0, 1],
            [100, "message", "Arrival"],
        ]
        targeted = dict(
            name="Tower",
            duration=1500,
            sources={"shot": compound},
            clips=[dict(source="shot", start=0, aim="object", target=key, loops=2)],
        )
        preview = edit("graph.update_node", index=1, sequence=targeted, preview=True)
        poses = preview["nodes"][1]["sequence"]["frames"]
        assert [f[0] for f in poses if f[1] == "message"] == [100, 850]
        assert any(f[1] == "camera" and f[5] != 0 for f in poses)
        assert any(f[1] == key and f[0] == 1500 and f[2] == 2 for f in poses)
        for bad in (
            [dict(source="missing", start=0)],
            [dict(source="pan", start=0, loops=0)],
            [dict(source="pan", start=0), dict(source="pan", start=100)],
        ):
            call(
                "graph.update_node",
                True,
                revision=call("studio.status")["revision"],
                index=1,
                sequence=dict(timeline, clips=bad),
            )
        edit("graph.update_node", index=1, sequence=timeline)
        edit("scene.save", overwrite=True)
        call("scene.open", path=f.name)
        assert call("graph.list")["nodes"][1]["sequence"]["frames"] == baked
        assert call("build.check")["bytes"] > 0
        edit(
            "graph.append",
            nodes=[
                dict(
                    type="action",
                    op="cutscene",
                    sequence=dict(timeline, name="Linked"),
                    input=0,
                )
            ],
        )
        changed = deepcopy(timeline)
        changed["sources"]["pan"]["frames"][1][2] = 2
        edit("graph.update_node", index=1, sequence=changed)
        linked = call("graph.list")["nodes"]
        assert (
            linked[1]["sequence"]["sources"]
            == linked[-1]["sequence"]["sources"]
            == changed["sources"]
        )
        edit("studio.undo")
        assert (
            call("graph.list")["nodes"][-1]["sequence"]["sources"]
            == timeline["sources"]
        )
        edit("graph.apply", nodes=nodes)
        for delay, expected in [(0.08, (1, 0)), (0.95, (1, 1)), (1.7, (0, 1))]:
            call("play.start")
            time.sleep(delay)
            if expected[0]:
                call("play.input", key="Enter")
            time.sleep(0.10)
            counts = call("play.inspect")["state"]["counters"]
            assert (
                counts.get("done") == 1
                and (counts["TowerSkipped"], counts.get("TowerSounds", 0)) == expected
            ), counts
            call("play.stop")
        assert not edit("scene.save", overwrite=True)["modified"]
        print(
            "Cutscene preview, undo, reopen, cancel and completion passed", flush=True
        )

        # A shared sequence can play in two different places. The set supplies
        # scenery without running its own start rule or becoming a door.
        call("project.create", path="shots", example="room")
        home = call("project.inspect")["currentRoom"]
        edit("project.create_level", name="Lookout")
        stage = call("project.inspect")["currentRoom"]
        edit(
            "graph.apply",
            nodes=[nodes[0], dict(type="action", op="add", value="wrong=1", input=0)],
        )
        edit("scene.save", overwrite=True)
        edit("project.open_level", room=home)
        intro = dict(name="Arrival", duration=1500, frames=seq["frames"][:2])
        edit(
            "graph.apply",
            nodes=[
                nodes[0],
                dict(nodes[1], sequence=dict(intro, setRoom=stage)),
                dict(type="trigger", op="enter", value="2,2,1,1"),
                dict(nodes[1], sequence=intro, input=2),
                dict(type="trigger", op="signal", value="ArrivalDone"),
                dict(nodes[3], input=4),
            ],
        )
        source = call("graph.list")["nodes"][1]["nodeId"]
        edit("graph.update_node", index=3, shareFromId=source)
        preview = edit("graph.update_node", index=3, insertKeyMs=750, preview=True)[
            "nodes"
        ]
        assert (
            len(preview[1]["sequence"]["frames"]) == 3
            and preview[1]["sequence"]["setRoom"] == stage
        )
        assert call("graph.list")["nodes"][3]["sequence"] == intro
        for bad in [
            dict(insertKeyMs=1600),
            dict(sequence=dict(intro, setRoom="../outside.picoscene")),
        ]:
            call(
                "graph.update_node",
                True,
                revision=call("studio.status")["revision"],
                index=3,
                **bad,
            )
        edit("graph.update_node", index=3, insertKeyMs=750)
        edit("graph.update_node", index=1, insertKeyMs=750)
        linked = call("graph.list")["nodes"]
        assert (
            len(linked[3]["sequence"]["frames"]) == 3
            and "setRoom" not in linked[3]["sequence"]
        )
        edit("graph.update_node", index=3, shareFrom=-1)
        edit("graph.update_node", index=3, insertKeyMs=500)
        assert len(call("graph.list")["nodes"][1]["sequence"]["frames"]) == 3
        edit("studio.undo")
        edit("studio.undo")
        edit("scene.save", overwrite=True)
        edit("project.open_level", room=stage)
        edit("project.open_level", room=home)
        linked = call("graph.list")["nodes"]
        assert linked[1]["sharedValue"] == linked[3]["sharedValue"] != ""
        assert call("build.check")["cutsceneSets"] == [stage]
        start = call("play.start")
        assert start["cutscene"]["setRoom"] == stage
        call("play.input", key="Enter")
        end = call("play.inspect")
        assert end["playerPose"] == start["playerPose"] and "cutscene" not in end
        assert (
            end["state"]["counters"]["done"] == 1
            and "wrong" not in end["state"]["counters"]
        )
        call("play.stop")
        print(
            "Shared cutscenes, set isolation, keyframe insertion and skip passed",
            flush=True,
        )

        # Project Explorer groups are editor metadata. No gameplay paths change.
        call("project.create", path="chapters", example="exploration")
        project_state = call("project.inspect")
        first = project_state["currentRoom"]
        second = next(p for p in project_state["rooms"] if p != first)
        original_links = call("world.inspect")["links"]
        assert call("studio.panels", panel="explorer", open=True)["panels"][
            "projectBrowser"
        ]
        assert not call("studio.panels", panel="rooms", toggle=True)["panels"][
            "explorer"
        ]

        def organize(operation, **args):
            before = call("project.inspect")
            plan = edit("project.organize", operation=operation, preview=True, **args)
            assert call("project.inspect") == before
            applied = edit(
                "project.organize", operation=operation, confirm=True, **args
            )
            assert applied["explorer"] == plan["explorer"]
            return applied["explorer"]

        organize("addGroup", name="Chapter 1")
        organize("addGroup", name="Forest", parent="Chapter 1")
        organize("move", room=second, parent="Chapter 1/Forest")
        organize("rename", room=second, name="Bridge")
        for bad in (
            dict(operation="move", group="Chapter 1", parent="Chapter 1/Forest"),
            dict(operation="move", room=second, parent="missing"),
            dict(operation="rename", room="../bad", name="Wrong"),
            dict(operation="addGroup", name="Chapter 1"),
        ):
            call(
                "project.organize",
                True,
                revision=call("studio.status")["revision"],
                preview=True,
                **bad,
            )
        assert (
            organize("rename", group="Chapter 1", name="Act I")["levels"][second][
                "group"
            ]
            == "Act I/Forest"
        )
        assert (
            organize("removeGroup", group="Act I")["levels"][second]["group"]
            == "Forest"
        )
        assert organize("undo")["levels"][second] == dict(
            name="Bridge", group="Act I/Forest"
        )
        assert organize("redo")["levels"][second]["group"] == "Forest"
        assert call("world.inspect")["links"] == original_links
        edit(
            "project.create_level",
            name="Copy",
            duplicate=True,
            sourceRoom=second,
            parent="Forest",
        )
        copied = call("project.inspect")
        assert copied["explorer"]["tabs"] == [first, copied["currentRoom"]]
        assert copied["explorer"]["levels"][copied["currentRoom"]]["group"] == "Forest"
        edit("project.open_level", room=second)
        assert edit("project.organize", operation="closeTab", room=first, confirm=True)[
            "tabs"
        ] == [copied["currentRoom"], second]
        call(
            "project.open",
            path=Path(call("studio.status")["project"]).resolve().relative_to(folder).as_posix(),
        )
        reopened = call("project.inspect")
        assert reopened["explorer"]["levels"][second] == dict(
            name="Bridge", group="Forest"
        )
        assert (
            reopened["entry"] == project_state["entry"]
            and reopened["rooms"] == copied["rooms"]
        )
        links = call("world.inspect")["links"]
        assert {k: links[k] for k in original_links} == original_links
        assert links[copied["currentRoom"]] == links[second]
        print(
            "Explorer groups, tabs, preview, Undo, invalid targets, saved links and reopening passed",
            flush=True,
        )

        created = call("project.create", path="rooms", example="room")
        manifest = Path(created["project"])
        initial = manifest.read_bytes()
        room = call("project.inspect")["currentRoom"]
        revision = created["revision"]
        assert any(
            b["id"] == 22 and b["previewOnly"] for b in call("project.boards")["boards"]
        )
        keys = call("project.boards")
        assert {"J", "F10", "Ctrl+7", "Enter", "?"} <= set(keys["deviceKeys"])
        assert "Delete" in keys["deviceKeys"] and "Backspace" in keys["desktopKeys"]
        assert not {"Home", "Back", "Backspace", "F1"} & set(keys["deviceKeys"])
        assert {"J", "Space", "Ctrl"} <= set(keys["desktopKeys"])
        bindings = {
            "Jump": {"desktop": ["Space", "J"], "device": ["Enter"], "3": ["J"]},
            "Inventory": {"desktop": ["I"], "device": ["I"]},
        }
        settings = dict(
            title="  My Game ",
            author="Ada",
            board="auto",
            previewBoard=22,
            grayLevels=4,
            inputs=bindings,
        )
        for bad in [
            {"bad action": {"desktop": ["A"]}},
            {"Jump": {"device": ["Back"]}},
            {"Jump": {"device": ["Backspace"]}},
            {"Jump": {"3": ["A", "A"]}},
            {"Jump": {"99": ["A"]}},
            {"Jump": {"desktop": "J"}},
            dict(bindings, Walk={"desktop": ["Space"]}),
            dict(bindings, Walk={"device": ["J"]}),
        ]:
            call(
                "project.settings",
                True,
                revision=revision,
                settings=dict(inputs=bad),
                overwrite=True,
            )
        assert (
            edit("project.settings", settings=settings, preview=True)["settings"][
                "title"
            ]
            == "My Game"
        )
        for patch in [
            dict(board=22),
            dict(board=3, previewBoard=9),
            dict(grayLevels=3),
            dict(extra=1),
        ]:
            call(
                "project.settings",
                True,
                revision=revision,
                settings=patch,
                overwrite=True,
            )
        call("project.settings", True, revision=revision, settings=settings)
        assert initial == manifest.read_bytes()
        edit("project.settings", settings=settings, overwrite=True)
        call(
            "project.settings",
            True,
            revision=revision,
            settings=settings,
            overwrite=True,
        )
        fixed = edit("project.settings", settings=dict(board=9), overwrite=True)[
            "settings"
        ]
        assert "previewBoard" not in fixed and fixed["author"] == "Ada"
        assert fixed["inputs"] == bindings
        review = edit("project.settings", settings={"inputs": {}}, preview=True)[
            "inputReview"
        ]
        assert (
            "Jump" in review[0]
            and call("project.inspect")["settings"]["inputs"] == bindings
        )
        first = len(call("graph.list")["nodes"])
        nodes = []
        for op in ("pressed", "held", "released"):
            index = first + len(nodes)
            nodes.extend(
                [
                    dict(
                        type="trigger",
                        op=op,
                        value="Inventory" if op == "pressed" else "Jump",
                        x=0,
                        y=index * 90,
                    ),
                    dict(
                        type="condition", op="always", input=index, x=220, y=index * 90
                    ),
                    dict(
                        type="action",
                        op="add",
                        value=op + "=1",
                        input=index + 1,
                        x=440,
                        y=index * 90,
                    ),
                ]
            )
        edit("graph.append", nodes=nodes)
        choices = call("graph.presets", index=first)
        assert choices["type"] == "Input" and any(
            v["label"] == "Jump" and v["source"] == "Project"
            for v in choices["choices"]
        )
        edit("graph.update_node", index=first, choice="Jump")
        call("play.start")
        call("play.input", key="J", mode="press")
        call("play.input", key="Space", mode="press")
        time.sleep(0.09)
        call("play.input", key="J", mode="release")
        counts = call("play.inspect")["state"]["counters"]
        assert (
            counts["pressed"] == 1 and counts["held"] >= 1 and "released" not in counts
        ), counts
        call("play.input", key="Space", mode="release")
        assert call("play.inspect")["state"]["counters"]["released"] == 1
        call("play.stop")
        edit("studio.undo")
        edit("studio.undo")
        assert len(call("graph.list")["nodes"]) == first
        print(
            "Input profiles, conflicts, graph choices, Play transitions and Undo passed",
            flush=True,
        )
        hud = dict(item="Token", corner="Top right")
        edit("game.settings", hud=hud, overwrite=True)
        assert edit("game.settings")["hud"] == hud
        assert call("project.inspect")["settings"] == fixed
        proposed = edit("project.create_level", name="Vault", preview=True)["room"]
        assert not (manifest.parent / proposed).exists()
        for bad in ["../bad", " ", ".hidden", "a/b"]:
            call(
                "project.create_level",
                True,
                revision=call("studio.status")["revision"],
                name=bad,
            )
        edit("project.create_level", name="Vault")
        info = call("project.inspect")
        assert info["entry"] == room and info["unreachable"] == [proposed]
        assert info["currentRoom"] == proposed
        call("project.create_level", True, revision=info["revision"], name="Vault")
        call(
            "project.open_level",
            True,
            revision=info["revision"],
            room="../Gem Audio.picoscene",
        )
        edit("project.open_level", room=room)
        mapping = call("world.inspect")
        door = next(d["id"] for d in mapping["doors"] if d["asset"] == "crate")
        link = dict(door=door, destination=proposed, heading=45)
        assert edit("world.update", **link, preview=True)["links"][room] == [proposed]
        assert call("world.inspect") == mapping
        call(
            "world.update",
            True,
            revision=mapping["revision"],
            door=door,
            destination=room,
        )
        call("world.update", True, revision=mapping["revision"], heading=361)
        edit("world.update", **link)
        call(
            "project.open_level",
            True,
            revision=call("studio.status")["revision"],
            room=proposed,
        )
        assert not call("project.inspect")["unreachable"]
        edit("studio.undo")
        assert call("world.inspect")["links"] == mapping["links"]
        assert len(call("build.budget")["rooms"]) == 2
        assert call("build.check")["includedRooms"] == [room]
        assert "Build check passed" in call("build.output")["report"]
        progress = call("project.dashboard")["pages"][0]["tasks"]
        assert (
            next(t for t in progress if t["name"] == "Compatibility check")["state"]
            == "done"
        )
        graph = {
            "start": dict(kind="start", to=["n1"]),
            "n1": dict(
                kind="menu", title="Choose", choices=["Play", "Exit"], to=["n2", "n3"]
            ),
            "n2": dict(kind="level", scene=room, to=["", ""]),
            "n3": dict(kind="exit", to=[]),
        }
        saved_flow = call("flow.inspect")["graph"]
        for kind, initial, other in [
            ("music", "Meadow", "Orbit"),
            ("sound", "Coin", "Jump"),
        ]:
            audio = edit(
                "flow.edit",
                graph=graph,
                operation="put",
                id="n4",
                node=dict(kind=kind, to=["n1"]),
            )["graph"]
            assert audio["n4"]["clip"] == presets[initial]["clip"]
            audio = edit(
                "flow.edit",
                graph=audio,
                operation="connect",
                id="start",
                port=0,
                target="n4",
            )["graph"]
            assert call("flow.check", graph=audio)["valid"]
            invalid = edit(
                "flow.edit",
                graph=audio,
                operation="put",
                id="n4",
                node=dict(audio["n4"], clip=""),
            )
            assert invalid["validation"]
            changed = edit(
                "flow.edit",
                graph=audio,
                operation="put",
                id="n4",
                node=dict(audio["n4"], clip=presets[other]["clip"]),
            )
            assert (
                not changed["validation"]
                and changed["graph"]["n4"]["clip"] == presets[other]["clip"]
            )
            assert call("flow.inspect")["graph"] == saved_flow
        trimmed = edit(
            "flow.edit", graph=graph, operation="removeButton", id="n1", port=0
        )["graph"]
        assert trimmed["n1"]["choices"] == ["Exit"] and trimmed["n1"]["to"] == ["n3"]
        call(
            "flow.edit",
            True,
            revision=call("studio.status")["revision"],
            graph=trimmed,
            operation="removeButton",
            id="n1",
            port=0,
        )
        for bad in [
            dict(skip=False),
            dict(choices=[1, 2]),
            dict(ms=-1),
            dict(condition="Key"),
        ]:
            call("flow.check", True, graph={**graph, "n1": {**graph["n1"], **bad}})
        call(
            "flow.check",
            True,
            graph={**graph, "n2": dict(kind="level", scene=room, to=[1, False])},
        )
        for bad in ["flag:local.switch", "item:Key,item:Key", "gold", ["Key"]]:
            call(
                "flow.check", True, graph={**graph, "n2": dict(graph["n2"], carry=bad)}
            )
        carry = "item:Brass Key,flag:ready,counter:gold,quest:watch"
        graph = edit(
            "flow.edit",
            graph=graph,
            operation="put",
            id="n2",
            node=dict(graph["n2"], carry=carry),
        )["graph"]
        assert graph["n2"]["carry"] == carry
        draft = edit(
            "flow.edit",
            graph=graph,
            operation="put",
            id="n4",
            node=dict(kind="branch", test="has", value="Key", to=["n3", "n1"]),
        )["graph"]
        draft = edit(
            "flow.edit",
            graph=draft,
            operation="connect",
            id="start",
            port=0,
            target="n4",
        )["graph"]
        cycle = deepcopy(draft)
        cycle["n4"]["to"][1] = "n4"
        call("flow.check", True, graph=cycle)
        group = edit(
            "flow.edit",
            graph=draft,
            operation="group",
            id="n1",
            saveAs="Welcome",
            confirm=True,
        )["group"]
        pasted = edit("flow.edit", graph=draft, operation="insertGroup", group=group)
        assert (
            set(pasted["mapping"]) == {"n1", "n3"}
            and pasted["graph"][pasted["id"]]["to"][0] == ""
        )
        edit("flow.save", graph=draft, overwrite=True)
        edit("play.project")
        assert call("play.inspect")["game"]["lastBranch"]["passed"] is False
        assert call("play.input", key="Enter")["game"]["kind"] == "level"
        call("play.stop")
        edit("flow.save", graph=graph, overwrite=True)
        prior = manifest.read_bytes()
        edit("project.set_opening", room=proposed, preview=True)
        call(
            "project.set_opening",
            True,
            revision=call("studio.status")["revision"],
            room=proposed,
        )
        assert manifest.read_bytes() == prior
        edit("project.set_opening", room=proposed, overwrite=True)
        info = call("project.inspect")
        assert (
            info["openingRoom"] == info["currentRoom"] == proposed
            and info["entry"] == room
        )
        assert info["flowConfigured"] and call("build.check")["entry"] == room
        edit("play.project")
        assert call("play.inspect")["game"]["kind"] == "menu"
        call("project.create_level", True, revision=info["revision"], name="Blocked")
        assert call("play.input", key="Down")["game"]["choice"] == 1
        call("play.input", key="Up")
        assert call("play.input", key="Enter")["game"]["room"] == room
        call("play.stop")
        assert not call("studio.status")["playing"]
        edit("play.project")
        call("play.input", key="Down")
        assert not call("play.input", key="Enter")["playing"]
        call("project.create", path="PicoTennis", example="picoTennis")
        assert call("build.check")["rooms"] == 3
        assert edit("build.play", keys="center right:350")["steps"] == [
            ["CENTER", 0],
            ["RIGHT", 350],
        ]
        assert edit("build.play", keys="enter j:150 ctrl+7 colon")["steps"] == [
            ["ENTER", 0],
            ["J", 150],
            ["CTRL+7", 0],
            ["COLON", 0],
        ]
        rev = call("studio.status")["revision"]
        call("build.play", True, revision=rev, keys="center:99999")
        call("build.play", True, revision=rev, keys="backspace")
        back = edit("build.play", keys="center right:350 back")
        assert (
            back["steps"][-1] == ["BACK", 0]
            and back["checkBack"]
            and not back["launched"]
        )
        for invalid in ("back center", "back back", "back:500"):
            call("build.play", True, revision=rev, keys=invalid)
        assert edit("build.play", keys="delete")["steps"] == [["DELETE", 0]]
        call(
            "build.play",
            True,
            revision=rev,
            confirm=True,
            port="/dev/mock",
            digest=edit("build.install")["digest"],
        )
        flow = call("flow.inspect")["graph"]
        assert (
            call("studio.status")["revision"] == rev
        ), "Inspecting Game Flow must preserve the project revision"
        stroke = dict(x=24, y=15, toX=120, toY=160, width=6, color="#efee44")
        draft = edit("flow.edit", operation="paint", id="n2", strokes=[stroke])
        assert (
            draft["graph"]["n2"]["art"] != flow["n2"]["art"]
            and call("flow.inspect")["graph"] == flow
        )
        call(
            "flow.edit",
            True,
            revision=rev,
            operation="paint",
            id="n2",
            strokes=[dict(stroke, x=320)],
        )
        targets = {"scenes/Clay.picoscene": {"Ready": 2}, "scenes/Tide.picoscene": {}}
        plan = edit("project.share_rules", targets=targets, preview=True)
        assert len(plan["rooms"]) == 2 and call("studio.status")["revision"] == rev
        call(
            "project.share_rules",
            True,
            revision=rev,
            targets=targets,
            confirm=True,
            digest="stale",
        )
        shared = edit(
            "project.share_rules", targets=targets, confirm=True, digest=plan["digest"]
        )
        assert shared["backup"].startswith(".studio/recovery/")
        assert call("project.inspect")["sharedGraph"]["targets"] == targets
        edit("project.open_level", room="scenes/Clay.picoscene")
        assert any(row[4] == "Ready=2" for row in call("graph.list")["rules"])
        before = edit("build.install")["digest"]
        trash = edit("project.asset", operation="cleanup", preview=True)
        assert trash["files"] and trash["bytes"] > 0
        call(
            "project.asset",
            True,
            revision=trash["revision"],
            operation="cleanup",
            confirm=True,
            digest="stale",
        )
        edit("project.asset", operation="cleanup", confirm=True, digest=trash["digest"])
        assert edit("build.install")["digest"] == before
        call("project.create", path="arena", example="arena")
        check_catalog("arena")
        before_arena = edit("game.settings")["arena"]
        arena = dict(
            enemyHP=8,
            shield=5,
            interval=2000,
            cooldown=125,
            magazine=3,
            reload=500,
            damage=2,
        )
        for bad in [
            dict(cooldown=0),
            dict(magazine=-2),
            dict(damage=1.5),
            dict(reload=10001),
        ]:
            call(
                "game.settings",
                True,
                revision=call("studio.status")["revision"],
                arena=dict(arena, **bad),
            )
        assert edit("game.settings", arena=arena, preview=True)["arena"] == arena
        assert edit("game.settings")["arena"] == before_arena
        edit("game.settings", arena=arena)
        assert edit("game.settings")["arena"] == arena
        edit("studio.undo")
        assert edit("game.settings")["arena"] == before_arena
        print(
            "Project upgrade, settings, levels, world links, budgets and project playback passed",
            flush=True,
        )

        for starter in ("tiles", "exploration"):
            call("project.create", path=starter, example=starter)
            assert call("project.inspect")["rooms"]
            if starter == "exploration":
                before = call("scene.objects")["objects"]
                ids = [o["id"] for o in before if not o["grid"]][:3]
                assert len(ids) == 3
                call("scene.select", id=ids[0], also=ids[1:])
                selected = call("scene.objects")["objects"]
                assert sum(o["selected"] for o in selected) == 3
                edit("scene.arrange", operation="alignX", preview=True)
                assert call("scene.objects")["objects"] == selected
                call(
                    "scene.arrange",
                    True,
                    revision=call("studio.status")["revision"],
                    operation="transform",
                    factor=-1,
                )
                result = edit(
                    "scene.arrange", operation="transform", factor=1.1, yaw=15
                )
                assert result["objects"] != selected
                edit("studio.undo")
                assert [(o["x"], o["z"]) for o in call("scene.objects")["objects"]] == [
                    (o["x"], o["z"]) for o in before
                ]
                call("scene.select", id=ids[0], also=ids[1:])
                assert (
                    sum(
                        o["hidden"]
                        for o in edit("scene.visibility", operation="hide")["objects"]
                    )
                    == 3
                )
                assert not any(
                    o["hidden"]
                    for o in edit("scene.visibility", operation="showAll")["objects"]
                )
                print(
                    "Group selection, transform, Undo and visibility passed", flush=True
                )
            flow = call("flow.inspect")
            assert flow["ports"]["start"] == ["Next"]
            graph = flow["graph"]
            call("flow.check", True, graph={"start": graph["start"]})
            graph["start"]["x"] = 77
            target = graph["start"]["to"]
            graph["start"]["to"] = ["n801"]
            graph["n801"] = dict(
                kind="music", clip=presets["Meadow"]["clip"], to=["n802"]
            )
            graph["n802"] = dict(kind="sound", clip=coin["clip"], to=["n801"])
            call("flow.check", True, graph=graph)
            graph["n802"]["to"] = target
            call(
                "flow.check",
                True,
                graph={**graph, "n802": dict(kind="sound", clip="bad", to=target)},
            )
            call("flow.check", graph=graph)
            call(
                "flow.save",
                True,
                revision=flow["revision"],
                graph=graph,
                overwrite=False,
            )
            edit("flow.save", graph=graph, overwrite=True)
            assert call("flow.inspect")["graph"]["start"]["x"] == 77
            edit("graph.insert_preset", key=presets["Audio reward"]["key"])
            for kind in ("music", "fx"):
                call(
                    "audio." + kind + ".add",
                    revision=call("studio.status")["revision"],
                    clip=clip,
                )
            call(
                "audio.fx.add",
                revision=call("studio.status")["revision"],
                clip="Ding|120|500",
            )
            info = call("graph.list")
            nodes = info["nodes"]
            fx1, fx2 = [n["index"] for n in nodes if n["op"] == "sound"][-2:]
            music = next(n["index"] for n in nodes if n["op"] == "music")
            call(
                "graph.update_node",
                True,
                revision=info["revision"],
                index=fx2,
                shareFrom=music,
            )
            call(
                "graph.update_node",
                revision=info["revision"],
                nodeId=nodes[fx2]["nodeId"],
                shareFromId=nodes[fx1]["nodeId"],
            )
            call(
                "graph.update_node",
                revision=call("studio.status")["revision"],
                index=fx1,
                stepMs=95,
            )
            info = call("graph.list")
            a, b = [info["nodes"][i] for i in [fx1, fx2]]
            assert a["sharedValue"] and a["sharedValue"] == b["sharedValue"]
            assert "|95|" in a["value"] and a["value"] == b["value"]
            call("graph.check", nodes=info["nodes"])
            call("scene.save", revision=info["revision"], overwrite=True)
            call("project.open", path=call("studio.status")["project"])
            info = call("graph.list")
            assert info["nodes"][fx2]["sharedValue"] == a["sharedValue"]
            assert info["nodes"][fx2]["nodeId"] == b["nodeId"]
            assert any(
                n["op"] == "sound" and n["value"] == "arg.jingle" for n in info["nodes"]
            )
            assert not any(
                a["kind"] in ("music", "sound") and "arg." in a["path"]
                for a in call("project.inspect")["assets"]
            )
            call(
                "graph.update_node",
                revision=info["revision"],
                index=fx2,
                shareFrom=-1,
                stepMs=110,
            )
            nodes = call("graph.list")["nodes"]
            assert "|95|" in nodes[fx1]["value"] and "|110|" in nodes[fx2]["value"]
            call(
                "scene.save", revision=call("studio.status")["revision"], overwrite=True
            )
            assert call("build.check")["bytes"] > 0
            call("build.app", path=starter + ".py")
            call("build.package", path=starter + ".zip")
            assert Path(call("build.output")["path"]).resolve() == folder / (starter + ".zip")
            call("project.archive", path=starter + "-source.zip")
            print(starter, "built and archived", flush=True)
        integer_routes(folder, edit)
        routed_callbacks(folder, edit)
        node_regressions(edit)
        midi_originals(folder, edit)
        song_timeline(folder, edit)
        shared_audio(folder, edit)
        # Create snapshots in the same envelope as the recovery timer. Recovery
        # embeds the document, independent of any newer room on disk.
        call("project.create", path="recovery", example="tiles")
        project = folder / "recovery/recovery.picoproject"
        room = folder / "recovery/scenes/main.picoscene"
        saved = room.read_bytes()
        record = folder / "recovery/.studio/recovery/check.snapshot"
        sample = json.loads((root / "examples/Gem Audio.picoscene").read_text())
        layout = sample.pop("nodeLayout")
        expected = sample["tiles"].pop("rules")

        def snapshot(original=room, nodes=layout):
            data = json.dumps(dict(graph=nodes)).encode()
            header = dict(
                file=original.as_posix(), project=project.as_posix(), draftBytes=len(data)
            )
            record.write_bytes(
                json.dumps(header).encode() + b"\n" + data + json.dumps(sample).encode()
            )

        def restore():
            info = call("studio.recovery", path=str(record))
            return call(
                "studio.recovery",
                path=str(record),
                revision=info["revision"],
                digest=info["digest"],
                confirm=True,
            )

        snapshot(nodes=[["corrupt"]])
        call("studio.recovery", True, path=str(record))
        snapshot(folder.parent / "outside.picoscene")
        call("studio.recovery", True, path=str(record))
        call("studio.recovery", True, path="../check.snapshot")
        snapshot()
        def snapshots():
            return [Path(p).resolve() for p in call("studio.recovery")["snapshots"]]

        assert record in snapshots()
        info = call("studio.recovery", path=str(record))
        assert (
            info["drafts"]["graph"] == layout and not call("studio.status")["modified"]
        )
        ticket = dict(
            path=str(record),
            revision=info["revision"],
            digest=info["digest"],
            confirm=True,
        )
        snapshot(nodes=layout[:-1])
        call("studio.recovery", True, **ticket)
        snapshot()
        edit("tiles.edit", title="Pending")
        call(
            "studio.recovery",
            True,
            **dict(ticket, revision=call("studio.status")["revision"]),
        )
        edit("studio.undo")
        call("studio.recovery", True, **ticket)
        assert restore()["recovered"] and record.exists()
        assert record not in snapshots()
        plan = call("graph.draft", operation="apply")
        assert plan["rules"] == expected and plan["pending"]
        apply = dict(
            operation="apply",
            revision=plan["revision"],
            digest=plan["digest"],
            confirm=True,
        )
        for bad in [dict(digest="stale"), dict(revision=0), dict(operation="discard")]:
            call("graph.draft", True, **dict(apply, **bad))
        assert call("graph.draft", operation="apply") == plan
        assert not call("graph.draft", **apply)["pending"]
        assert call("graph.list")["rules"] == expected
        edit("studio.undo")
        assert not call("graph.list")["rules"]
        edit("studio.redo")
        assert call("graph.list")["rules"] == expected
        call(
            "scene.save",
            True,
            revision=call("studio.status")["revision"],
            overwrite=True,
        )
        assert not edit("scene.save", path="rescued.picoscene")["recovered"]
        assert room.read_bytes() == saved and not record.exists()
        call("project.open", path="recovery/recovery.picoproject")
        invalid = deepcopy(layout)
        invalid[2][5] = -1
        snapshot(nodes=invalid)
        assert restore()["pending"]
        call("graph.draft", True, operation="apply")
        discard = call("graph.draft", operation="discard")
        assert not discard["rules"] and discard["pending"]
        assert not edit(
            "graph.draft", operation="discard", digest=discard["digest"], confirm=True
        )["pending"]
        assert not call("graph.list")["rules"]
        edit("scene.save", path="discarded.picoscene")
        assert room.read_bytes() == saved
        print(
            "Workspace recovery, draft validation, conflict, discard and Undo passed",
            flush=True,
        )
        # A recovered 3D draft must never produce an all-resident header by accident.
        call("project.create", path="draft3d", example="room")
        project = folder / "draft3d/draft3d.picoproject"
        room = folder / "draft3d/scenes/main.picoscene"
        record = folder / "draft3d/.studio/recovery/check.snapshot"
        sample = json.loads((folder / "Switchyard.picoscene").read_text())
        sample.pop("rules")
        nodes = deepcopy(layout[:3])
        nodes[2][1:3] = ["stream", "12"]
        snapshot(room, nodes)
        assert restore()["pending"]
        plan = call("graph.draft", operation="apply")
        for preview in (True, False):
            failure = call(
                "build.header",
                True,
                preview=preview,
                path="pending",
                name="Draft",
                revision=plan["revision"],
            )
            assert (
                "graph draft" in failure["error"] and not (folder / "pending").exists()
            ), failure
        assert call("graph.draft", operation="apply") == plan
        edit("graph.draft", operation="apply", digest=plan["digest"], confirm=True)
        assert (
            edit("build.header", preview=True, path="pending", name="Draft")[
                "streamRadius"
            ]
            == 12
        )
        assert not (folder / "pending").exists()
        assert edit("build.header", path="pending", name="Draft")["streamRadius"] == 12
        assert "StreamLevel" in (folder / "pending/Draft.hpp").read_text()
        edit("scene.save", path="recovered-3d.picoscene")
        assert call("studio.walkthrough", step=3)["visible"]
        assert edit("studio.quit", confirm=True)["queued"]
        assert server.wait(timeout=5) == 0
    finally:
        server.stdin.close()
        try:
            assert server.wait(timeout=5) == 0
        except subprocess.TimeoutExpired:
            server.kill()
            raise

    if os.name == "posix":
        # Only the mock mpremote and optional compiler are on PATH.
        mockbin = folder / "test-bin"
        mockbin.mkdir()
        card = folder / "sd"
        card.mkdir()
        marker = mockbin / "contact"
        remote = mockbin / "mpremote"
        remote.write_text(f"""#!{sys.executable}
from pathlib import Path
import sys
sys.path.insert(0, {str(root / 'tests')!r})
from check_install import run
Path({str(marker)!r}).touch()
if sys.argv[1:] == ["connect","list"]:
    print("/dev/mock TEST123 2e8a:0005 PicoCalc")
else:
    assert sys.argv[1:3] == ["connect","id:TEST123"]
    if sys.argv[3:] != ["resume","reset"]:
        run(Path(sys.argv[sys.argv.index("run")+1]).read_text(),Path({str(card)!r}),Path(sys.argv[sys.argv.index("mount")+1]))
""")
        remote.chmod(0o700)
        compiler = mockbin / "mpy-cross"
        compiler.write_text("#!/bin/sh\nexit 1\n")
        compiler.chmod(0o700)
        server = subprocess.Popen(
            [str(Path(sys.argv[1]).resolve()), "--mcp-device", work],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            encoding="utf-8",
            env=dict(env, PATH=str(mockbin), PYTHONDONTWRITEBYTECODE="1"),
        )
        try:
            rpc(
                "initialize",
                protocolVersion="2025-11-25",
                capabilities={},
                clientInfo={"name": "test", "version": "1"},
            )
            call("scene.open", path="Gem Audio.picoscene")
            call("build.package", True, path="bad-compiler.zip")
            assert not (folder / "bad-compiler.zip").exists() and not marker.exists()
            compiler.unlink()
            if shutil.which("mpy-cross"):
                compiler.symlink_to(shutil.which("mpy-cross"))
            plan = edit("build.install")
            assert edit("build.play")["digest"] == plan["digest"]
            assert (
                plan["deviceAccess"] and not plan["installed"] and not marker.exists()
            )
            request = dict(confirm=True, port="/dev/mock", digest=plan["digest"])
            rev = call("studio.status")["revision"]
            call("build.install", True, revision=rev, **dict(request, digest="stale"))
            assert not marker.exists()
            assert call("build.devices")["ports"] == ["/dev/mock"] and marker.exists()
            assert edit("build.install", **request)["verified"]
            dest = folder / plan["sdPath"].lstrip("/")
            data = folder / plan["dataPath"].lstrip("/")
            assert hashlib.sha256(dest.read_bytes()).hexdigest() == plan["moduleDigest"]
            assert hashlib.sha256(data.read_bytes()).hexdigest() == plan["dataDigest"]
            dest.write_bytes(b"other game")
            conflict = call("build.install", True, revision=rev, **request)["conflict"]
            assert dest.read_bytes() == b"other game" and conflict != plan["digest"]
            call("build.install", True, revision=rev, approved="bad", **request)
            old = dest.parent.parent / (dest.stem + ".py")
            old.write_bytes(b"old game")
            legacy = call(
                "build.install", True, revision=rev, approved=conflict, **request
            )["legacy"]
            assert (
                old.read_bytes() == b"old game" and dest.read_bytes() == b"other game"
            )
            assert edit(
                "build.install", approved=conflict, legacyApproved=legacy, **request
            )["verified"]
            assert (
                old.with_suffix(".py.studio-previous").read_bytes() == b"old game"
                and not old.exists()
            )
            assert hashlib.sha256(dest.read_bytes()).hexdigest() == plan["moduleDigest"]
            assert hashlib.sha256(data.read_bytes()).hexdigest() == plan["dataDigest"]
            print(
                "Simulated install, conflict, backup and SD verification passed",
                flush=True,
            )
        finally:
            server.stdin.close()
            try:
                assert server.wait(timeout=5) == 0
            except subprocess.TimeoutExpired:
                server.kill()
                raise

    # Opt-in commands address only this isolated, offscreen editor.
    server = subprocess.Popen(
        [sys.argv[1], "--mcp-ui", work],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        env=env,
        encoding="utf-8",
    )
    try:
        rpc(
            "initialize",
            protocolVersion="2025-11-25",
            capabilities={},
            clientInfo={"name": "test", "version": "1"},
        )
        assert call("studio.commands")["commands"]
        call("project.create", path="Ribbon Adventure", preset="adventure")

        def control(**fields):
            for i in range(10):
                items = call("ui.list")["controls"]
                for c in items:
                    if all(c.get(k) == v for k, v in fields.items()):
                        return c
                time.sleep(0.1)
            raise AssertionError(
                (fields, [c["name"] for c in items if c["name"]][-30:])
            )

        call("project.create", path="Trail UI", example="honeybound")
        call("studio.panels", panel="inspector", open=True)
        call("ui.key", id=control(name="Trail_Projectroute", enabled=True)["id"], key="Space")
        call("ui.invoke", id=control(name="Trail_Honeybound")["id"])
        call("ui.invoke", id=control(name="TrailTrace")["id"])
        call("ui.invoke", id=control(name="Trail_Desktop")["id"])
        call("ui.invoke", id=control(name="TrailName")["id"], text="example")
        call("studio.panels", panel="inspector", open=False)
        call("studio.panels", panel="inspector", open=True)
        call("ui.invoke", id=control(name="Trail_Save")["id"])
        trail = call("play.route", revision=call("studio.status")["revision"],
                     operation="loadProject", name="example")["route"]
        assert trail["checkpoints"][-1]["state"]["save"] == "Resumed"
        call("ui.invoke", id=control(name="Trail_Projectroute")["id"])
        call("studio.panels", panel="inspector", open=False)

        call("project.open", path="Ribbon Adventure/Ribbon Adventure.picoproject")

        def project_command(key):
            commands = call("studio.commands")["commands"]
            call(
                "studio.command",
                id=next(c["id"] for c in commands if c["commandId"] == key),
            )

        assert any(
            t["article"] == "65-first-adventures.html"
            for t in call("studio.help", query="King Rebuilt")["articles"]
        )
        assert any(
            t["article"] == "64-adventure-story.html"
            for t in call("studio.help", query="Classic court")["articles"]
        )
        assert call("studio.panels", panel="help", open=True)["panels"]["help"]
        control(label="Search help")
        assert not call("studio.panels", panel="help", open=False)["panels"]["help"]
        project_command("project.new-game")
        assert control(label="Game presets")["items"] == [
            "3D Scene",
            "2D Tile Map",
            "2D Point and Click Adventure",
            "Rhythm Game",
        ]
        call("ui.invoke", id=control(label="Game presets")["id"], row=2)
        assert control(name="ProjectName")["text"] == "My Adventure"
        project_command("project.examples")
        example_list = control(label="Game examples")
        examples = example_list["items"]
        assert {
            "A Slightly Dead King",
            "King Rebuilt",
            "PicoTennis",
            "Candlelight",
            "Moon Vault",
            "Gem Trail",
            "One Room",
        } <= set(examples)
        call("ui.invoke", id=example_list["id"], row=examples.index("King Rebuilt"))
        assert control(name="ProjectName")["text"] == "King Rebuilt"
        call("ui.invoke", id=control(text="Cancel")["id"])
        assert control(name="ProjectName")["text"] == "My Adventure"
        call("ui.invoke", id=control(text="Cancel")["id"])
        assert not call("studio.status")["modified"]
        layout = call("studio.layout")
        assert {
            "7/Room",
            "7/Place",
            "7/Interactions",
            "7/Sprites",
            "7/Logic",
            "7/Test",
        } <= set(layout["groups"])
        assert {
            "Adventure › Walk Area",
            "Adventure › Motion",
            "Adventure › Paint background",
            "Adventure › Bitmap Font Designer",
        } <= set(layout["commands"])
        controls = call("ui.list")["controls"]
        buttons = [c.get("text") for c in controls if c["class"] == "QToolButton"]
        for title in ("Save", "New Room", "Play Room", "Select", "Character"):
            assert buttons.count(title) == 1, (title, buttons)
        assert not {"Move", "Play Scene", "New sprite"}.intersection(buttons)
        assert not any(
            c["name"] in ("AdventureTools", "AdventurePlacement") for c in controls
        )
        call(
            "ui.invoke",
            id=next(c["id"] for c in controls if c.get("text") == "Character"),
        )
        assert any(c["label"] == "Room artwork" for c in call("ui.list")["controls"])
        assert not call("studio.status")["modified"]
        assert isinstance(call("sprite.drafts")["drafts"], list)
        call("sprite.drafts", True, id="absent", remove=True, preview=True)

        def pencil():
            return next(
                c
                for c in call("sprite.shortcuts")["commands"]
                if c["command"] == "Pencil"
            )

        assert pencil()["keys"] == ["B"]
        for key in ["E", "F10", "Menu", "Ctrl+Shift+P"]:
            call("sprite.shortcuts", True, command="Pencil", keys=[key], preview=True)
        change = dict(command="Pencil", keys=["Ctrl+Alt+B"])
        call("sprite.shortcuts", preview=True, **change)
        assert pencil()["keys"] == ["B"]
        call("sprite.shortcuts", confirm=True, **change)
        assert pencil()["keys"] == change["keys"]
        call("sprite.shortcuts", command="Pencil", reset=True, confirm=True)
        assert pencil()["keys"] == ["B"]
        panel = call("studio.panels", panel="sprite", open=True)
        assert panel["panels"]["sprite"] and panel["spriteTabs"] == ["New sprite"]
        call("studio.panels", True, spriteTab=1)
        assert not call("studio.panels", panel="sprite", toggle=True)["panels"][
            "sprite"
        ]
        assert call("studio.panels", spriteTab=0)["panels"]["sprite"]
        source_cancel = next(
            c for c in call("ui.list")["controls"] if c.get("text") == "Cancel"
        )
        call("ui.invoke", id=source_cancel["id"])
        time.sleep(0.15)
        assert not call("studio.panels")["spriteTabs"]
        # The Tools tab belongs to the prop that opened it, even when hidden.
        call("project.open", path="prefab-test/prefab-test.picoproject")
        linked = [o for o in call("scene.objects")["objects"] if o["prefabSource"]]
        call("scene.select", id=linked[-1]["id"])
        project_command("project.linked-properties")
        assert "yaw" in control(name="LinkedProperty")["items"]
        call("ui.invoke", id=control(name="LinkedOperation")["id"], row=3)
        call("studio.panels", panel="tools", open=False)
        # A document switch must also respect a dirty tab hidden behind the canvas.
        blocked = call("scene.open", True, path="Gem Audio.picoscene")
        assert "Linked Properties" in str(blocked), blocked
        project_command("project.linked-properties")
        assert control(name="LinkedOperation")["items"][3] == "Make unique"
        assert (
            len(
                [
                    t
                    for t in call("studio.panels")["tools"]
                    if t.startswith("Linked Properties")
                ]
            )
            == 1
        )
        call("scene.select", id=linked[-2]["id"])
        revision = call("studio.status")["revision"]
        call("ui.invoke", id=control(text="Apply")["id"])
        time.sleep(0.1)
        assert call("studio.status")["revision"] == revision
        call("ui.invoke", id=control(text="Cancel")["id"])
        time.sleep(0.1)
        call("scene.open", path="Gem Audio.picoscene")
        music = next(n for n in call("graph.list")["nodes"] if n["op"] == "music")
        call("graph.open_editor", index=music["index"])
        time.sleep(0.2)
        assert control(name="TrackName")["text"] == "Firefly"
        call("ui.invoke", id=control(name="SaveTrack")["id"])
        time.sleep(0.1)
        assert (
            "Tower"
            in call(
                "studio.saved_items",
                kind="generator",
                favorite="Tower",
                enabled=True,
                confirm=True,
            )["items"]
        )
        assert (
            "Tower"
            not in call(
                "studio.saved_items",
                kind="generator",
                favorite="Tower",
                enabled=False,
                confirm=True,
            )["items"]
        )
        preset = call("asset.generators")["generators"][0]["recipe"]
        save = dict(kind="preset", save="Forest test", recipe=preset)
        assert (
            "Forest test"
            not in call("studio.saved_items", **save, preview=True)["items"]
        )
        call("studio.saved_items", True, **save)
        call("studio.saved_items", **save, confirm=True)
        call("studio.saved_items", True, **save, confirm=True)
        assert (
            call("studio.saved_items", kind="preset", read="Forest test")["recipe"]
            == preset
        )
        call("studio.saved_items", kind="preset", remove="Forest test", confirm=True)
        assert (
            "Firefly"
            in call("studio.saved_items", kind="track", remove="Firefly", preview=True)[
                "items"
            ]
        )
        call("studio.saved_items", True, kind="track", remove="Firefly")
        assert (
            "Firefly"
            not in call(
                "studio.saved_items", kind="track", remove="Firefly", confirm=True
            )["items"]
        )
        call("ui.invoke", id=control(name="MidiEditor")["id"])
        r = control(name="MidiRecord")
        call("ui.pointer", id=r["id"], x=10, y=10)
        time.sleep(0.1)
        assert control(name="MidiRecord")["text"] == "End take"
        assert "0 notes" in control(name="MidiTakeStatus")["label"]
        call("ui.invoke", id=control(text="C4")["id"])
        assert "1 note" in control(name="MidiTakeStatus")["label"]
        call("ui.invoke", id=control(name="MidiRecord")["id"])
        assert len(control(name="MidiTrack")["items"]) == 3
        call("ui.key", id=control(name="MidiStudio")["id"], key="Esc")
        assert control(name="TrackName")["text"] == "Firefly"
        call("ui.invoke", id=control(name="MidiEditor")["id"])
        call("ui.invoke", id=control(name="MidiGamePreview")["id"])
        call("ui.invoke", id=control(name="MidiPublish")["id"])
        time.sleep(0.2)
        assert not call("studio.status")["modified"]
        call("scene.open", path="Gem Audio.picoscene")
        edited = call("audio.music.edit", nodeId=music["nodeId"])
        assert (
            len(edited["source"]["song"]["tracks"]) == 2
            and edited["source"]["track"] == 1
        )
        print(
            "UI controls, input, Escape, game preview and standalone source reopen passed"
        )
    finally:
        server.stdin.close()
        try:
            assert server.wait(timeout=5) == 0
        except subprocess.TimeoutExpired:
            server.kill()
            raise


# These operations run in mcp-delivery against saved games. The device mock
# above uses a POSIX executable and never opens a physical USB connection.
delivery = {
    "audio.fx.edit",
    "audio.music.edit",
    "graph.apply",
    "play.breakpoint",
    "studio.capture",
}
untested = discovered - successful - delivery
if os.name != "posix":
    untested.discard("build.devices")
assert not untested, sorted(untested)


# A directory in place of the preferences file simulates a failed write even as root.
if sys.platform.startswith("linux"):
    with tempfile.TemporaryDirectory() as work:
        (Path(work) / "PicoGameEngine" / "SceneStudio.conf").mkdir(parents=True)
        env = dict(
            os.environ,
            QT_QPA_PLATFORM="offscreen",
            XDG_CONFIG_HOME=work,
            XDG_DATA_HOME=work,
            HOME=work,
        )
        with subprocess.Popen(
            [sys.argv[1], "--mcp", work],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            env=env,
            encoding="utf-8",
        ) as server:
            rpc(
                "initialize",
                protocolVersion="2025-11-25",
                capabilities={},
                clientInfo={"name": "test", "version": "1"},
            )
            before = call("studio.settings")["settings"]
            failed = call(
                "studio.settings",
                True,
                settings=dict(
                    theme="Forest",
                    midiVelocity=85,
                    ribbonMode="Compact",
                    snapLayers=True,
                ),
                confirm=True,
            )
            assert "Could not save" in failed["error"]
            assert call("studio.settings")["settings"] == before
            server.stdin.close()
