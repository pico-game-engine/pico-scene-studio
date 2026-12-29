"""Rebuild the four-room checkpoint route. Optional second argument collects both exports."""
from pathlib import Path
import shutil
import sys
import tempfile
import time
from check_integrity import editor


def create(studio):
    call = studio.call
    call("project.create", path="Relay", example="moonvault")
    studio.edit("project.create_level", kind="rhythm", name="Relay")

    def connection():
        return call("project.dashboard")["pages"][0]["tasks"][2]

    assert connection()["state"] == "attention"
    chart = dict(lanes=7, notes=[[6, 0, 0], [11, 5, 3]], stepMs=125, goal=90, window=200)
    assert studio.edit("tiles.edit", beatmap=chart)["startClip"]
    studio.edit("scene.save", overwrite=True)
    graph = call("flow.inspect")["graph"]
    graph["n6"] = dict(kind="level", scene="scenes/Relay.picoscene", carry="item:Key",
                       to=["n3", "n6"], checkpoint=True, x=704, y=0)
    graph["n3"]["x"] = 980
    graph["n2"]["to"][0] = "n6"
    assert call("flow.check", graph=graph)["valid"]
    studio.edit("flow.save", graph=graph, overwrite=True)
    assert connection()["state"] == "done" and "4 of 4" in connection()["detail"]
    assert not call("studio.problems")["issues"]
    call("project.archive", path="Relay-Project.zip")
    call("build.package", path="Relay.zip")


def play(studio):
    call = studio.call
    studio.edit("play.project")

    def check(room):
        game = call("play.inspect")["game"]
        assert game["room"] == "scenes/"+room+".picoscene", game
        assert game["state"]["bag"] == {"Key": 1}, game
        return game["state"]["counters"]

    for _ in range(7):
        call("play.input", key="Return")
        time.sleep(.045)
    check("Relay")
    time.sleep(2.6)
    assert check("Relay")["Hits"] == 0
    call("play.input", key="Return")
    start = time.monotonic()
    time.sleep(.07)
    assert not check("Relay").get("Hits")
    for pos, key, mode in ((.75, "Left", "tap"), (1.375, "O", "press"), (1.83, "O", "release")):
        time.sleep(max(0, start+pos-time.monotonic()))
        call("play.input", key=key, mode=mode)
    time.sleep(.7)
    assert check("Relay")["Accuracy"] == 100
    call("play.input", key="Return")
    time.sleep(.1)
    check("Dungeon")
    call("play.stop")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        with editor(root) as s:
            create(s)
            play(s)
        if len(sys.argv) > 2:
            out = Path(sys.argv[2])
            out.mkdir(exist_ok=True, parents=True)
            shutil.copytree(root/"Relay", out/"Relay")
            shutil.copy(root/"Relay.zip", out/"Relay-PicoCalc.zip")
            shutil.copy(root/"Relay-Project.zip", out)
