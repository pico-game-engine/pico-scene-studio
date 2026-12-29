"""Exercise the actual one-minute autosave and an interrupted Studio process in a throwaway profile."""
import json
from pathlib import Path
import tempfile
import time
import zipfile

from rebuild_king import studio

with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    with studio(root) as call:
        call("project.create", path="Gate", preset="adventure")
        scene, = root.rglob("*.picoscene")
        saved = scene.read_bytes()
        manifest, = root.rglob("*.picoproject")
        story = dict(classic=False, intro="Welcome", first="flag_open", second="flag_locked",
                     endings=["Open", "Locked", "Other"], hints=[["", "Try it.", "Turn it."]])
        call(operation="editStory", story=story, confirm=True, revision=call("studio.status")["revision"])
        assert call("studio.status")["modified"]
        start = time.monotonic()
        while not list(root.rglob("*.snapshot")):
            assert time.monotonic() - start < 72, "RecoveryTimer did not save a snapshot"
            time.sleep(1)
            call("studio.status")
        assert not call("studio.recovery")["snapshots"]
        print("Snapshot after %.1f seconds, locked" % (time.monotonic() - start))
        call.process.kill()
        call.process.wait()
    with studio(root) as call:
        record, = call("studio.recovery")["snapshots"]
        info = call("studio.recovery", path=record)
        ticket = dict(path=record, revision=info["revision"], confirm=True)
        call("studio.recovery", reject=True, digest="stale", **ticket)
        assert call("studio.recovery", digest=info["digest"], **ticket)["recovered"]
        assert call(operation="story")["story"] == story
        rev = call("studio.status")["revision"]
        target = root/"Playable.zip"
        archive = dict(path=target.name, recovered=True)
        call("project.archive", path=target.name, reject=True)
        call("project.archive", **archive, reject=True)
        call("project.archive", **archive, revision=rev-1, reject=True)
        preview = call("project.archive", revision=rev, preview=True, **archive)
        assert not preview["written"] and preview["recoveredRoom"] == "scenes/Start.picoscene"
        assert not target.exists() and Path(record).exists()
        # The same path may now belong to another project or room.
        for path, key in ((manifest, "assetProject"), (scene, "adventure")):
            before = path.read_bytes()
            doc = json.loads(before)
            if path == manifest:
                doc[key] = "a432557e-b105-4055-907c-439f24954651"
            else:
                doc[key]["id"] = 9
            path.write_text(json.dumps(doc))
            call("project.archive", revision=rev, reject=True, **archive)
            path.write_bytes(before)
            assert not target.exists()
        assert call("project.archive", revision=rev, **archive)["written"]
        call("project.archive", revision=rev, reject=True, **archive)
        assert call("studio.status")["recovered"] and scene.read_bytes() == saved
        call("scene.save", revision=rev, overwrite=True, reject=True)
        assert not call("scene.save", revision=rev, path="Recovered.picoscene")["recovered"]
        assert scene.read_bytes() == saved and not Path(record).exists()
        assert b"Turn it." in (root/"Recovered.picoscene").read_bytes()
        print("Recovered story, blocked stale ticket and overwrite, saved separately, original unchanged")
    with zipfile.ZipFile(target) as z:
        assert z.testzip() is None
    with studio(root) as call:
        restore = dict(path=target.name, destination="restored")
        plan = call("project.archive", **restore)
        assert plan["indexed"] and not (root/"restored").exists()
        copy = call("project.archive", confirm=True, digest=plan["digest"], **restore)
        call("project.open", path=copy["project"])
        assert call(operation="story")["story"] == story
        assert call(operation="play", keys=["enter", "enter", "h"])["view"][5] == "Try it."
        assert scene.read_bytes() == saved
        print("Recovered hint played in a fresh process from a separate archive extraction")
