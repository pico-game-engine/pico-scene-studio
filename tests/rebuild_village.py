"""Generate, archive and package a medieval village in a fresh directory using Studio MCP."""
import sys
import zipfile
from pathlib import Path
from rebuild_king import studio


def build(root):
    root.mkdir()
    with studio(root) as call:
        def edit(tool, **params):
            return call(tool, revision=call("studio.status")["revision"], **params)

        call("project.create", path="Village", preset="room")
        recipes = {g["kind"]: g["recipe"] for g in call("asset.generators")["generators"]}
        recipes["Sign"].update(width=.8, height=1.35)
        meshes = {}
        instances = []

        def place(kind, x, z, yaw=0, board=False, **event):
            if kind not in meshes:
                options = dict(name="Village "+kind, recipe=recipes[kind], profile="Minimal", style=1)
                if board:
                    options.update(bakeBillboard=True, walk=kind == "Guard", directions=4)
                preview = edit("asset.generate", preview=True, **options)
                model = edit("asset.generate", saveToLibrary=True, **options)
                assert preview["asset"] == model["asset"]
                meshes[kind] = model
                print(kind, model["type"], model["budget"]["triangles"], model["budget"]["sheetBytes"])
            key = meshes[kind]["asset"]
            edit("scene.place", asset=key, x=x, z=z)
            obj = call("scene.objects")["objects"][-1]
            instances.append(obj["id"])
            if yaw:
                edit("object.update", id=obj["id"], properties=dict(yaw=yaw))
            if event:
                edit("object.event", id=obj["id"], event=dict(trigger="interact", **event))

        place("Sign", -4.6, -1.22, 90, board=True, prompt="Read notice", give="Pass", once=True,
              message="Royal notice: take one pass. Two would be treason.")
        place("Building", 1, -5)
        place("House", 6, 5, 180, board=True)
        place("Market Stall", -1, 4, 180, board=True)
        place("Gate", 10, 0, 90)
        place("Fence", 10, -3.5, 90, board=True)
        place("Fence", 10, 3.5, 90, board=True)
        place("Cart", 5, -2, 90, board=True)
        place("Barrel", 1, 2, board=True)
        place("Tree", -4, -4, board=True)
        place("Tree", 7, -6, board=True)
        place("Tree", -5, 5, board=True)
        place("Guard", -2, 0, 90, board=True, prompt="Show pass", required="Pass", give="Seal",
              message="Stamped. Now you may legally stand here.", otherwise="Read the notice first.")
        edit("graph.apply", nodes=[
            dict(type="trigger", op="start", x=0, y=0),
            dict(type="condition", op="always", input=0, x=220, y=0),
            dict(type="action", op="stream", value="24", input=1, x=440, y=0)])
        edit("scene.save", overwrite=True)
        call("project.archive", path="Village-source.zip")

    # A new library and a different folder must suffice even if the original is missing.
    clean = root/"clean"
    clean.mkdir()
    with zipfile.ZipFile(root/"Village-source.zip") as archive:
        archive.extractall(clean/"copy")
    with studio(clean) as call:
        call("project.open", path=str(next((clean/"copy").rglob("*.picoproject"))))
        assert [o["id"] for o in call("scene.objects")["objects"]] == instances
        sources = {}
        for record in call("project.inspect")["assets"]:
            if record["kind"] == "model":
                data = call("project.asset_read", id=record["id"])
                sources[data["asset"]] = data["recipe"]
        for model in meshes.values():
            saved = call("asset.inspect", asset=model["asset"])
            if model["type"] == "mesh":
                assert saved["recipe"] == model["recipe"]
            else:
                assert saved["type"] == "billboard"
                assert sources[model["sourceAsset"]] == model["recipe"]
        for line in call("build.check")["runtime"]:
            print(line)
        result = call("build.package", path="Village-PicoCalc.zip")
        assert result["compiled"]
        Path(result["path"]).rename(root/"Village-PicoCalc.zip")


if __name__ == "__main__":
    build(Path(sys.argv[2]).resolve())
