"""Run gameplay-parity through CTest. Only a missing simulator can skip this test."""
import argparse
from itertools import zip_longest
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


HERE = Path(__file__).resolve().parent


def compare(desktop, player, mode):
    elapsed = 0
    for i, (a, b) in enumerate(zip_longest(desktop, player), 1):
        if a is None or b is None:
            raise AssertionError(f"{mode} input {i}: different replay lengths")
        elapsed += a["ms"]
        where = f"{mode} input {i} ({a['key']} at {elapsed} ms)"
        for j, (left, right) in enumerate(zip_longest(a["actions"], b["actions"]), 1):
            if left != right:
                raise AssertionError(f"{where}, event {j}: desktop {left!r}, SD {right!r}")
        for field in ("key", "ms", "message", "room", "counters", "bag", "cut"):
            if a[field] != b[field]:
                raise AssertionError(f"{where}, {field}: desktop {a[field]!r}, SD {b[field]!r}")


def check_route(rows):
    # Prevent a vacuous pass if both players lose the same behavior.
    assert rows[0]["counters"] == {"first": 1, "second": 1}
    assert rows[1]["message"] == "Locked" and rows[1]["counters"]["denials"] == 1
    assert "rings" not in rows[2]["counters"] and rows[3]["counters"]["rings"] == 1
    assert rows[5]["message"] == "Game saved" and rows[6]["bag"] == {"Pass": 2}
    assert rows[7]["message"] == "Game loaded" and rows[7]["bag"] == {"Pass": 1}
    assert rows[8]["room"] == "rooms/tower.picoscene" and rows[9]["cut"] == "Arrival"
    assert not rows[10]["cut"] and rows[10]["counters"]["ArrivalSkipped"] == 1
    assert rows[10]["counters"]["visits"] == 1 and rows[10]["message"] == "Welcome"


def run(args, folder):
    replay, routing, shared, delivery = [folder/p for p in ("replay", "routing", "shared", "delivery")]
    for work in (replay, routing, shared, delivery):
        work.mkdir()
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen", HOME=str(folder),
               XDG_CONFIG_HOME=str(folder), XDG_DATA_HOME=str(folder),
               APPDATA=str(folder), LOCALAPPDATA=str(folder))
    # Studio normally looks in the user's home for mpy-cross. Preserve that
    # lookup when the test redirects settings and saves to a temporary home.
    paths = [Path.home()/".local/bin", Path.home()/"pico/micropython/mpy-cross/build"]
    env["PATH"] = os.pathsep.join([env["PATH"], *map(str, paths)])

    def simulate(name, cwd):
        subprocess.run([args.simulator, "-X", "heapsize=4m", HERE/(name+"_sim.py"), args.root],
                       cwd=cwd, env=env, check=True)

    def extract(path):
        with zipfile.ZipFile(path) as archive:
            for name in archive.namelist():
                if name.startswith("picoware/apps/games/"):
                    archive.extract(name, path.parent)

    subprocess.run([args.world, "--replay", replay], env=env, check=True)
    desktop = json.loads((replay/"desktop.json").read_bytes())
    # The exported app gets just the clock and buttons, never expected states.
    inputs = [[step["ms"], step["key"]] for step in desktop]
    (replay/"desktop.json").unlink()
    (replay/"inputs.json").write_text(json.dumps(inputs))
    extract(replay/"Replay.zip")
    simulate("replay", replay)
    for mode in ("silent", "speaker"):
        player = json.loads((replay/(mode+".json")).read_bytes())
        if args.inject_mismatch:
            player[1]["actions"][0] = "unexpected"
        compare(desktop, player, mode)
        print(mode, len(player), "matching snapshots", flush=True)
    check_route(desktop)

    subprocess.run([sys.executable, HERE/"check_mcp.py", args.editor, "--replay-fixtures"],
                   env=dict(env, STUDIO_ROUTE_CAPTURE=str(routing), STUDIO_SHARED_CAPTURE=str(shared)),
                   check=True)
    simulate("routing", routing)
    simulate("shared_audio", shared)
    subprocess.run([sys.executable, HERE/"check_mcp_delivery.py", args.editor, delivery],
                   env=env, check=True)
    for name in ("tiles", "keydoor"):
        extract(delivery/(name+".zip"))
    simulate("mcp_delivery", delivery)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("world", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("simulator", nargs="?")
    parser.add_argument("--inject-mismatch", action="store_true")
    args = parser.parse_args()
    args.root = args.root.resolve()
    exe = "micropython.exe" if os.name == "nt" else "micropython"
    args.simulator = (Path(args.simulator).resolve() if args.simulator else
                      args.root/"builds/MicroPython/desktop"/exe)
    if not args.simulator.is_file():
        print("Skipped, Picoware simulator missing at", args.simulator)
        sys.exit(77)
    with tempfile.TemporaryDirectory() as work:
        run(args, Path(work))
