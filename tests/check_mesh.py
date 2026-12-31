"""Model edits through Studio's public MCP API, across independent processes."""
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory

from check_integrity import editor, reject


def closed(model):
    assert model["diagnostics"]["closed"], model["diagnostics"]
    edges = Counter()
    for face in model["faces"]:
        v = list(map(tuple, face["vertices"]))
        edges.update(zip(v, v[1:] + v[:1]))
    assert edges and all(n == edges[b, a] == 1 for (a, b), n in edges.items())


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
    assert "Repair Mesh" in catalog["meshOperations"]
    revision = studio.call("studio.status")["revision"]
    preview = edit(asset=copy["asset"], operation="Repair Mesh", preview=True)
    assert studio.call("studio.status")["revision"] == revision
    assert preview["repair"]["removed"] == [12] and preview["repair"]["after"]["closed"]
    assert preview["faces"] == box["faces"]
    closed(edit(asset=copy["asset"], operation="Repair Mesh"))
    blocked(asset=key, operation="Repair Mesh")
    blocked(asset=copy["asset"], operation="Repair Mesh", faces=[0], preview=True)
    house = edit(asset="house", operation="Repair Mesh", preview=True)
    assert house["repair"]["internalFaces"] == 4 and house["triangles"] == 16
    closed(house)
    fixed = edit(asset="house", operation="Repair Mesh")
    assert fixed["repair"] == house["repair"]
    uv = edit(asset=fixed["asset"], uv={"op":"autoUnwrap", "whole":True, "sharp":True}, preview=True)
    assert uv["uv"]["invalid"] == [] and uv["uv"]["overlap"] == []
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
    far = edit(asset=key, operation="Duplicate", amount=2)
    nested = edit(asset=far["asset"], faces=list(range(12, 24)), scale=[.5]*3, offset=[-2, 0, 0])
    hollow = edit(asset=nested["asset"], operation="Difference", faces=list(range(12)))
    closed(hollow)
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
    studio.edit("scene.place", asset="house", x=3, z=3)
    target = studio.call("scene.objects")["objects"][-1]["id"]
    replace = dict(asset="house", operation="Repair Mesh", id=target)
    assert edit(**replace, preview=True)["affected"] == [target]
    assert studio.call("object.inspect", id=target)["asset"] == "house"
    edit(**replace)
    assert studio.call("object.inspect", id=target)["asset"] == fixed["asset"]
    studio.edit("studio.undo")
    assert studio.call("object.inspect", id=target)["asset"] == "house"
    studio.edit("scene.save", path="result.picoscene")
    return wide, edit(asset=key, operation="Subdivide", preview=True)["asset"]


with TemporaryDirectory() as tmp:
    with editor(Path(tmp)) as session:
        wide, subdivided = exercise(session)
    with editor(Path(tmp)) as session:
        session.call("scene.open", path="result.picoscene")
        model = session.call("asset.inspect", asset=wide["asset"], geometry=True)
        closed(model)
        assert [f["vertices"] for f in model["faces"]] == [f["vertices"] for f in wide["faces"]]
        other = session.edit("asset.edit", name="Panel", primitive="Box", operation="Subdivide", preview=True)
        assert subdivided == other["asset"]
