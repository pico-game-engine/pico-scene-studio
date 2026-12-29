"""Export the three teaching projects in separate clean profiles, including playable SD packages.

Run with the Studio executable and an empty output directory. Requires mpy-cross.
"""
from pathlib import Path
import json
import shutil
import sys
import tempfile
import zipfile

from rebuild_king import game_data, studio, verify


def publish(example, name, out):
    with tempfile.TemporaryDirectory() as source, tempfile.TemporaryDirectory() as clean:
        source, clean = Path(source), Path(clean)
        with studio(source) as call:
            call("project.create", path="Bad", preset=example, reject=True)
            call("project.create", path=name, example=example)
            project, = source.rglob("*.picoproject")
            owner = json.loads(project.read_bytes())["assetProject"]
            assert all(json.loads(p.read_bytes())["assetProject"] == owner for p in source.rglob("*.picoscene"))
            info = call("project.inspect")
            assert not info["unreachable"]
            archive = source/(name+"-Project.zip")
            call("project.archive", path=archive.name)
            with zipfile.ZipFile(archive) as z:
                assert z.testzip() is None
                z.extractall(clean)
            print(name, len(info["rooms"]), "rooms")
            if example == "kingRebuilt":
                assert len(info["rooms"]) == 8
                story = call(operation="story")["story"]
                dialogue = call(operation="inspect")["dialogue"]
                assert len(dialogue) == 239 and len(story["faces"]) == 18
                rooms = []
                for room in info["rooms"]:
                    call("project.open_level", room=room, revision=call("studio.status")["revision"])
                    rooms.append(call(operation="inspect")["room"])
                rooms.sort(key=lambda room: room["id"])
                call("project.create", path=name, example=example, reject=True)
                call("project.create", path="Another", example=example)
                assert json.loads((source/"Another/Another.picoproject").read_bytes())["assetProject"] != owner
                call("project.create", path="Original", example="king")
                call("build.package", path="original.zip")
                expected = game_data(source/"original.zip")
        with studio(clean) as call:
            if example == "kingRebuilt":
                verify(clean, call, rooms, story, dialogue, expected)
            else:
                manifest, = clean.rglob("*.picoproject")
                call("project.open", path=str(manifest.relative_to(clean)))
                assert call("project.inspect")["rooms"] == info["rooms"]
                assert call("build.package", path=name+"-PicoCalc.zip")["compiled"]
        for file in [archive, clean/(name+"-PicoCalc.zip"), *clean.glob("*.json")]:
            shutil.copyfile(file, out/file.name)


if __name__ == "__main__":
    out = Path(sys.argv[2])
    out.mkdir(exist_ok=True)
    assert not list(out.iterdir())
    for example, name in (("kingRebuilt", "KingRebuilt"), ("moonvault", "MoonVault"), ("candlelight", "Candlelight")):
        publish(example, name, out)
