"""Model edits through Studio's public MCP API, across independent processes."""
from collections import Counter
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

from check_integrity import editor, reject


# Only XDG guarantees that this test's library is under the temporary directory.
isolated_library = sys.platform.startswith("linux")


def closed(model):
    assert model["diagnostics"]["closed"], model["diagnostics"]
    edges = Counter()
    for face in model["faces"]:
        v = list(map(tuple, face["vertices"]))
        edges.update(zip(v, v[1:] + v[:1]))
    assert edges and all(n == edges[b, a] == 1 for (a, b), n in edges.items())


def volume(model):
    total = 0
    for face in model["faces"]:
        (a, b, c), (d, e, f), (g, h, i) = face["vertices"]
        total += a * (e*i - f*h) - b * (d*i - f*g) + c * (d*h - e*g)
    return total / 6


def exercise(studio):
    def edit(**args):
        return studio.edit("asset.edit", name="Panel", geometry=True, **args)

    def blocked(**args):
        reject(studio, "asset.edit", revision=studio.call("studio.status")["revision"], name="Panel", **args)

    catalog = studio.call("asset.generators")
    assert "Edge loop" in catalog["selections"] and "Set dimension" in catalog["precisionTools"]
    for primitive in catalog["primitives"]:
        shape = edit(primitive=primitive, preview=True)
        if primitive in ("Plane", "Triangle"):
            assert len(shape["diagnostics"]["boundaryEdges"]) in (3, 4)
        else:
            closed(shape)
    preview = edit(asset="crate", faces=[0], projectUV=-1, preview=True)
    assert preview["uvDiagnostics"]["collapsed"] == []
    projected = edit(asset="crate", faces=[0], projectUV=-1)
    assert projected["faces"] == preview["faces"]
    model = projected["asset"]
    painted = edit(asset=model, texture={"fill": "#ffffff"}, saveToLibrary=isolated_library)
    assert painted["uvDiagnostics"]["collapsed"] == []
    baked = edit(asset=painted["asset"], uv={"action": "bake"}, preview=True)
    assert not baked["textured"] and baked["faces"] == projected["faces"]
    unwrapped = edit(asset=model, uv={"action": "unwrap"})
    assert unwrapped["uvDiagnostics"] == {"mapped": True, "outside": [], "collapsed": [], "overlap": []}
    target = unwrapped["asset"]
    def uv(action, **options):
        return edit(asset=target, preview=True, uv=dict(action=action, **options))
    corners = [pair for face in unwrapped["faces"] for pair in face["uv"]]
    result = uv("transform", corners=[0, 1], pins=[1], u=.25)
    moved = [pair for face in result["faces"] for pair in face["uv"]]
    assert moved[1:] == corners[1:] and abs(moved[0][0] - corners[0][0] - .25) < 1e-6
    island = uv("transform", island=0, v=.125)
    assert sum(a != b for a, b in zip(island["faces"], unwrapped["faces"])) == 2
    assert uv("pack")["uvDiagnostics"]["overlap"] == []
    assert uv("snap", width=128)["faces"][0]["uv"][0][0] * 128 % 1 == 0
    assert uv("stitch", edges=[0])["faces"][0] != unwrapped["faces"][0]
    assert uv("clearTint")["faces"] == unwrapped["faces"]
    inspected = studio.call("asset.inspect", asset=target, geometry=True)
    assert inspected["uvDiagnostics"] == unwrapped["uvDiagnostics"]
    assert [f["uv"] for f in inspected["faces"]] == [f["uv"] for f in unwrapped["faces"]]
    for spec in ({"action":"bogus"}, {"action":"snap", "width": 100},
                 {"action":"transform", "pins":[-1]}, {"action":"transform", "corners":[36]},
                 {"action":"transform", "scale":0}, {"action":"transform", "move":1},
                 {"action":"stitch", "edges":[0,1]}):
        blocked(asset=target, uv=spec, preview=True)
    blocked(asset=target, faces=[1], uv={"action":"transform", "corners":[0]})
    blocked(asset=target, uv={"action":"pack"}, projectUV=0)
    box = edit(primitive="Box")
    key = box["asset"]
    assert box["budget"]["geometryBytes"] == 480
    for op, args in [("Bevel", dict(edges=[0])), ("Subdivide", dict(faces=[0, 1]))]:
        result = edit(asset=key, operation=op, **args)
        closed(result)
        closed(studio.call("asset.inspect", asset=result["asset"], geometry=True))
    open_box = edit(asset=key, operation="Delete", faces=[6, 7])
    assert len(open_box["diagnostics"]["boundaryEdges"]) == 4
    closed(edit(asset=open_box["asset"], selection="Boundary", operation="Fill Hole"))
    flipped = edit(asset=key, operation="Flip winding", faces=[0], preview=True)
    assert flipped["diagnostics"]["invertedFaces"] == [0]
    copy = edit(asset=key, operation="Duplicate", faces=[0], amount=0)
    assert copy["diagnostics"]["duplicateFaces"] == [0, 12]
    assert edit(asset=copy["asset"], operation="Cleanup", faces=[6])["faces"] == copy["faces"]
    assert edit(asset=copy["asset"], operation="Cleanup", faces=[12])["faces"] == box["faces"]
    blocked(asset=copy["asset"], operation="Decimate", faces=[6])
    reduced = edit(primitive="Pyramid", operation="Decimate", amount=50)
    closed(reduced)
    assert reduced["triangles"] == 4
    pair = edit(asset=key, operation="Duplicate", amount=.3)
    assert pair["diagnostics"]["islands"] == 2
    for op in ("Union", "Difference", "Intersection"):
        args = dict(asset=pair["asset"], operation=op, faces=list(range(12)))
        preview = edit(**args, preview=True)
        solid = edit(**args)
        assert preview["faces"] == solid["faces"]
        closed(solid)
        # Reuse the output as the input of another Boolean.
        again = edit(asset=solid["asset"], operation="Duplicate", amount=.13)
        closed(edit(asset=again["asset"], operation="Union", faces=list(range(solid["triangles"]))))
    # Small, non-collinear fragments must survive clipping and serialization.
    for primitive in ("Sphere", "Torus", "Capsule"):
        source = edit(primitive=primitive)
        both = edit(asset=source["asset"], operation="Duplicate", amount=.2)
        volumes = {}
        for op in ("Intersection", "Difference", "Union"):
            args = dict(asset=both["asset"], operation=op, faces=list(range(source["triangles"])))
            preview = edit(**args, preview=True)
            closed(preview)
            volumes[op] = volume(preview)
            actual = edit(**args)
            assert actual["asset"] == preview["asset"]
            closed(studio.call("asset.inspect", asset=actual["asset"], geometry=True))
        # A closed result must also represent the requested solid.
        original = volume(source)
        assert 0 < volumes["Intersection"] < original
        assert abs(volumes["Union"] + volumes["Intersection"] - 2*original) < 1e-5 * original
        assert abs(volumes["Difference"] + volumes["Intersection"] - original) < 1e-5 * original
    tiny = edit(primitive="Box", size=.001)
    closed(tiny)
    assert edit(asset=tiny["asset"], operation="Cleanup")["faces"] == tiny["faces"]
    far = edit(asset=key, operation="Duplicate", amount=2)
    nested = edit(asset=far["asset"], faces=list(range(12, 24)), scale=[.5]*3, offset=[-2, 0, 0])
    hollow = edit(asset=nested["asset"], operation="Difference", faces=list(range(12)))
    closed(hollow)
    # A cavity wall must remain inward. A translated selection isn't a separate solid.
    fixed = edit(asset=hollow["asset"], operation="Recalculate normals", saveToLibrary=isolated_library)
    closed(fixed)
    assert fixed["faces"] == hollow["faces"] and abs(volume(fixed) - .875) < 1e-6
    for size in (1, .001):
        translated = edit(primitive="Box", size=size, offset=[2, 2, 2])
        for options in ({}, {"faces": [0]}):
            repaired = edit(asset=translated["asset"], operation="Recalculate normals", **options)
            assert repaired["faces"] == translated["faces"]
        reversed_face = edit(asset=translated["asset"], operation="Flip winding", faces=[0])
        repaired = edit(asset=reversed_face["asset"], operation="Recalculate normals", faces=[0])
        closed(repaired)
        # Compare vertices since reversing one triangle can unpair its quad.
        assert [f["vertices"] for f in repaired["faces"]] == [f["vertices"] for f in translated["faces"]]

    first_half = list(range(12))
    reversed_pair = edit(asset=pair["asset"], operation="Flip winding", faces=list(range(12, 24)))
    for op in ("Difference", "Intersection", "Union"):
        for preview in (True, False):
            blocked(asset=reversed_pair["asset"], operation=op, faces=first_half, preview=preview)
    # Two distinct planes only 5e-6 apart must not be welded together.
    close_pair = edit(asset=tiny["asset"], operation="Duplicate", amount=.000005)
    for op, fraction in (("Intersection", .995), ("Union", 1.005), ("Difference", .005)):
        cut = edit(asset=close_pair["asset"], operation=op, faces=first_half)
        closed(cut)
        assert abs(volume(cut) / volume(tiny) - fraction) < 1e-5

    ambiguous = edit(asset=key, operation="Duplicate", amount=5e-7)
    for op in ("Union", "Intersection"):
        blocked(asset=ambiguous["asset"], operation=op, faces=first_half, preview=True)

    inset = edit(asset=far["asset"], operation="Inset", amount=.1, faces=[0, 1, 12, 13])
    closed(inset)
    for index, center in ((0, 0), (12, 2)):
        xs = [v[0] for v in inset["faces"][index]["vertices"]]
        assert abs(min(xs) - center + .4) < 1e-6 and abs(max(xs) - center - .4) < 1e-6
    for face in inset["faces"][24:]:
        a, b, c = face["vertices"]
        assert (b[0]-a[0])*(c[2]-a[2]) > (b[2]-a[2])*(c[0]-a[0])
    assert hollow["diagnostics"]["islands"] == 2
    blocked(asset=key, operation="Union", faces=[0])
    ring = edit(asset=key, edges=[0], selection="Edge ring", preview=True)["selection"]
    assert ring["mode"] == "edges" and len(ring["indices"]) == 8
    boundary = edit(primitive="Plane", selection="Boundary", preview=True)["selection"]
    assert len(boundary["indices"]) == 4
    grown = edit(asset=key, faces=[0], selection="Grow", preview=True)["selection"]
    assert len(grown["indices"]) == 4
    assert edit(asset=key, faces=grown["indices"], selection="Shrink", preview=True)["selection"]["indices"] == [0]
    assert edit(primitive="Torus", edges=[0], selection="Edge loop", preview=True)["selection"]["indices"]
    blocked(asset=key, selection="Edge loop", faces=[0], preview=True)
    blocked(asset=key, selection="Boundary")
    assert edit(asset=key, selection="Boundary", preview=True)["selection"]["indices"] == []
    recipe = catalog["generators"][0]["recipe"]
    tree = studio.edit("asset.generate", name="Tree", recipe=recipe)["asset"]
    renamed = studio.edit("asset.edit", asset=tree, name="Orchard tree")["asset"]
    assert studio.call("asset.inspect", asset=renamed)["recipe"] == recipe
    before = studio.call("asset.list")
    blocked(asset=tree, selection="Shrink", faces=[0], offset=[2, 0, 0], saveToLibrary=isolated_library)
    blocked(asset=key, selection="Boundary", projectUV=1)
    blocked(asset=key, selection="Boundary", scale=[2, 1, 1], preview=True)
    assert studio.call("asset.list") == before and studio.call("asset.inspect", asset=tree)["recipe"] == recipe
    blocked(asset=key, precision="Snap to vertex", amount=0)
    blocked(asset=key, precision="Set dimension", amount=-1)
    wide = edit(asset=key, precision="Set dimension", axis=0, amount=2)
    assert wide["selection"]["dimensions"] == [2, 1, 1]
    moved = edit(asset=key, precision="Align minimum", axis=1, amount=.2)
    snapped = edit(asset=moved["asset"], precision="Snap to grid", amount=.5)
    for a, b in zip(snapped["faces"], box["faces"]):
        for v, w in zip(a["vertices"], b["vertices"]):
            assert all(abs(x-y)<1e-6 for x, y in zip(v, w))
    joined = edit(asset=pair["asset"], precision="Snap to vertex", faces=list(range(12)), amount=36)
    assert joined["faces"][0]["vertices"][0] == joined["faces"][12]["vertices"][0]
    studio.edit("scene.place", asset=key, x=1, z=1)
    first = studio.call("scene.objects")["objects"][0]["id"]
    studio.edit("scene.duplicate")
    second = studio.call("scene.objects")["objects"][-1]["id"]
    studio.edit("object.update", id=second, properties={"pitch": 30})
    blocked(asset=key, id=first, all=True, bakeBillboard=True, preview=True)
    change = dict(asset=key, id=first, precision="Set dimension", amount=2)
    assert edit(**change, preview=True)["affected"] == [first]
    edit(**change)
    assert studio.call("object.inspect", id=first)["asset"] == wide["asset"]
    studio.edit("studio.undo")
    assert studio.call("object.inspect", id=first)["asset"] == key
    studio.edit("studio.redo")
    studio.edit("scene.save", path="result.picoscene")
    return wide, edit(asset=key, operation="Subdivide", preview=True)["asset"], fixed["asset"], painted


with TemporaryDirectory() as tmp:
    with editor(Path(tmp)) as session:
        wide, subdivided, hollow, painted = exercise(session)
    if isolated_library:
        # Create malformed and mismatched siblings only in the isolated test library.
        saved = next(Path(tmp).rglob(hollow + ".json"))
        broken = saved.with_name("import-broken.json")
        mismatch = saved.with_name("import-mismatch.json")
        broken.write_bytes(b"{")
        mismatch.write_bytes(saved.read_bytes())
    with editor(Path(tmp)) as session:
        if isolated_library:
            listing = session.call("asset.list")
            reopened = session.call("asset.inspect", asset=painted["asset"], geometry=True)
            assert reopened["textured"] and reopened["uvDiagnostics"]["collapsed"] == []
            assert [f["uv"] for f in reopened["faces"]] == [f["uv"] for f in painted["faces"]]
            assert hollow in listing["assets"]
            for file in (broken, mismatch):
                assert any(file.name in issue for issue in listing["warnings"])
            assert broken.read_bytes() == b"{" and mismatch.read_bytes() == saved.read_bytes()
            restored = session.call("asset.inspect", asset=hollow, geometry=True)
            closed(restored)
            assert abs(volume(restored) - .875) < 1e-6
        session.call("scene.open", path="result.picoscene")
        model = session.call("asset.inspect", asset=wide["asset"], geometry=True)
        closed(model)
        assert [f["vertices"] for f in model["faces"]] == [f["vertices"] for f in wide["faces"]]
        other = session.edit("asset.edit", name="Panel", primitive="Box", operation="Subdivide", preview=True)
        assert subdivided == other["asset"]


def naming(work):
    with editor(work) as studio:
        project = studio.call("project.create", path="names", preset="room")["project"]
        root = (work / project).parent
        original = studio.edit("asset.edit", primitive="Box", name="Copper Box",
                               texture={"fill": "#eeddaa"})["asset"]
        for x in (2, 4):
            studio.edit("scene.place", asset=original, x=x, z=2)

        def objects():
            return studio.call("scene.objects")["objects"]

        first, second = [o["id"] for o in objects()]
        studio.edit("object.update", id=second, properties={"name": "Custom door"})
        if isolated_library:
            label = dict(asset=original, label="Local crate")
            studio.edit("asset.organize", preview=True, **label)
            assert objects()[0]["displayName"] == "Copper Box"
            studio.edit("asset.organize", confirm=True, **label)
            assert [o["displayName"] for o in objects()] == ["Local crate", "Custom door"]
            assert studio.call("asset.inspect", asset=original)["name"] == "Copper Box"
        for invalid in ("   ", "two\nlines", "x"*256):
            reject(studio, "asset.edit", revision=studio.call("studio.status")["revision"],
                   asset=original, name=invalid, preview=True)
        copy = dict(asset=original, name="New crate", id=first)
        predicted = studio.edit("asset.edit", preview=True, **copy)["asset"]
        assert objects()[0]["asset"] == original
        assert studio.edit("asset.edit", **copy)["asset"] == predicted != original
        assert [o["asset"] for o in objects()] == [predicted, original]
        studio.edit("studio.undo")
        assert [o["asset"] for o in objects()] == [original, original]
        studio.edit("scene.save", overwrite=True)
        studio.edit("project.create_level", name="Other", duplicate=True)
        studio.call("scene.select", id=objects()[1]["id"])
        studio.edit("scene.visibility", operation="lock")
        assert objects()[1]["locked"]

        def models():
            return {a["name"]: a for a in studio.call("project.inspect")["assets"] if a["canRenameModel"]}

        old = models()["Copper Box"]
        assert len(old["uses"]) == 2
        rename = dict(operation="renameModel", id=old["id"], name="Crimson Box")
        before = {p: p.read_bytes() for p in root.rglob("*.pico*") if p.is_file()}
        review = studio.edit("project.asset", preview=True, **rename)
        assert set(old["uses"]+[old["path"]]) <= set(review["files"])
        reject(studio, "project.asset", revision=review["revision"], confirm=True, digest="stale", **rename)
        assert all(p.read_bytes() == data for p, data in before.items())
        result = studio.edit("project.asset", confirm=True, digest=review["digest"], **rename)
        for file in review["files"]:
            assert (root / result["backup"] / file).read_bytes() == before[root / file]
        assert objects()[1]["locked"]
        assert set(models()) == {"Crimson Box"}
        names = {a["name"] for a in studio.call("project.inspect")["assets"]}
        assert {"Crimson Box-uv", "Crimson Box-texture", "Crimson Box-editor"} <= names
        assert models()["Crimson Box"]["path"] == old["path"]
        assert [o["displayName"] for o in objects()] == ["Crimson Box", "Custom door"]
        current = objects()[0]["asset"]
        assert current != original and studio.call("asset.inspect", asset=current)["textured"]
        # The second room now uses both versions. Replacing the first with the
        # second must merge the import slots without merging their instances.
        replacement = studio.edit("asset.edit", asset=current, name="New crate", id=objects()[0]["id"])["asset"]
        assert replacement == predicted
        studio.edit("scene.save", overwrite=True)
        entries = models()
        reject(studio, "project.asset", revision=studio.call("studio.status")["revision"],
               operation="renameModel", id=entries["Crimson Box"]["id"], name="NEW CRATE", preview=True)
        change = dict(operation="replace", id=entries["Crimson Box"]["id"], replacement=entries["New crate"]["id"])
        review = studio.edit("project.asset", preview=True, **change)
        studio.edit("project.asset", confirm=True, digest=review["digest"], **change)

    with editor(work) as studio:
        studio.call("project.open", path=project)
        info = studio.call("project.inspect")
        assert {"New crate-uv", "New crate-texture", "New crate-editor"} <= {a["name"] for a in info["assets"]}
        for room in info["rooms"]:
            studio.edit("project.open_level", room=room)
            props = objects()
            assert [o["asset"] for o in props] == [replacement, replacement]
            assert [o["displayName"] for o in props] == ["New crate", "Custom door"]
            if room == info["openingRoom"]:
                assert [o["id"] for o in props] == [first, second]


with TemporaryDirectory() as tmp:
    naming(Path(tmp))


# Nested texture replacements change the containing model's identity, too.
with TemporaryDirectory() as tmp:
    with editor(Path(tmp)) as session:
        session.call("project.create", path="dependencies", preset="room")
        for i, color in enumerate(("#ffcc11", "#113355")):
            asset = session.edit("asset.edit", primitive="Box", name=f"Box{i}", texture={"fill": color})
            session.edit("scene.place", asset=asset["asset"], x=2+i, z=2)
        board = session.edit("asset.edit", primitive="Box", name="Side View", bakeBillboard=True)
        session.edit("scene.place", asset=board["asset"], x=4, z=3)
        session.edit("scene.save", overwrite=True)
        session.edit("project.create_level", name="Other", duplicate=True)
        entries = {item["name"]: item["id"] for item in session.call("project.inspect")["assets"]}
        before = [o["asset"] for o in session.call("scene.objects")["objects"]]
        session.edit("project.asset", operation="replace", confirm=True,
                     id=entries["Box0-texture"], replacement=entries["Box1-texture"])
        session.edit("project.asset", operation="renameModel", confirm=True,
                     id=entries["Side View"], name="Moved billboard")
        for room in session.call("project.inspect")["rooms"]:
            session.edit("project.open_level", room=room)
            after = [o["asset"] for o in session.call("scene.objects")["objects"]]
            assert after[0] != before[0] and after[1] == before[1] and after[2] != before[2]
            assert session.call("asset.inspect", asset=after[2])["name"] == "Moved billboard"
