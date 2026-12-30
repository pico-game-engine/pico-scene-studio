"""Opt-in PicoCalc Pico 2 W test using a dedicated USB connection and temporary SD games.

Use Python with mpremote installed. For --only King, export examples/King
as King-PicoCalc.zip for the standalone input and heap checks.
For other games run creator_release.py first, or
rebuild_village.py for --only Village or check_relay.py for --only Relay. Set --uid to the USB serial and --port
to the corresponding device. Each test interrupts and restarts Picoware. Use
only trusted packages produced locally. No installation or existing save is used.
"""
import argparse
import hashlib
import json
from pathlib import Path
import secrets
import time
import zipfile

from mpremote.transport_serial import SerialTransport
from serial.tools.list_ports import comports


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def measure_budget(args, app, run):
    rhythm = args.budget == "BeatFoundry"
    clips = {"HomePort": "", "Key": ""}
    if not rhythm:
        with zipfile.ZipFile(args.packages/"Beacon-PicoCalc.zip") as archive:
            for line in archive.read("picoware/apps/games/Beacon.dat").splitlines():
                if not line.startswith(b"#@clip "):
                    break
                clip = json.loads(line[7:])[0]
                clips[clip.split("|")[0]] = clip
    if args.speaker:
        # Allocate native audio buffers before the player fragments the heap.
        run("""print("Initializing native audio")
gc.collect()
assert vm.audio is not None and vm.audio.initialized
print("Native audio ready", vm.audio.volume, gc.mem_free())""")
    run("""assert vm.add(View('desktop_view', desktop.run, desktop.start, desktop.stop), True)
assert vm.current_view.active
app, fixture, music, effect = %r, %r, %r, %r
gc.collect()
start_us = ticks_us()
game = vm.app_loader.load_app(app, 'games')
assert game and vm.create_view("picoware/apps/games/"+app)
assert vm.current_view.active and vm.current_view.name == app and not alerts
elapsed = ticks_diff(ticks_us(), start_us)
gc.collect()
print('Loaded us', elapsed, machine.freq(), vm.draw.get_mode(), gc.mem_free())
""" % (app, args.budget, clips["HomePort"], clips["Key"]))
    workload = "foundry_budget.py" if rhythm else "runtime_budget.py"
    run(Path(__file__).with_name(workload).read_text())
    run("budget(%r)" % args.speaker)
    run("""from picoware.system.buttons import BUTTON_BACK
def check_back():
    vm._button = BUTTON_BACK
    vm.current_view.run(vm)
    vm._button = -1
    for i in range(30):
        assert vm.current_view.name == 'desktop_view' and vm.current_view.active
        vm.current_view.run(vm)
        sleep_ms(100)
    assert not alerts
    print("Back and 30 desktop updates passed")
game = None
check_back()
gc.collect()
assert vm.create_view("picoware/apps/games/"+app)
assert vm.current_view.active and vm.current_view.name == app and not alerts
check_back()
""")


def test(args, name):
    app = "StTest"+secrets.token_hex(5)
    base = "/sd/picoware/apps/games/"+app
    print(name, "temporary slot", base, flush=True)
    save = ".sav" if name in ("King", "KingRebuilt") else ".flow.sav"
    files = [base+ext for ext in (".mpy", ".dat", save, save+".bak", save+".tmp")]
    with zipfile.ZipFile(args.packages/(name+"-PicoCalc.zip")) as z:
        bundle = {}
        for ext in (".mpy", ".dat"):
            entry, = [i for i in z.namelist() if i.endswith(ext)]
            bundle[base+ext] = z.read(entry)
    port = Path(args.port).resolve(strict=True)
    require(any(Path(p.device).resolve() == port and p.serial_number == args.uid for p in comports()),
            "USB device does not match the requested serial")
    t = SerialTransport(str(port), timeout=5)
    t.serial.write_timeout = 4

    def run(code, timeout=60):
        _, error = t.exec_raw(code, timeout=timeout, data_consumer=lambda b: print(
            b.decode("utf-8", "replace"), end="", flush=True))
        require(not error, error.decode("utf-8", "replace"))

    created = entered = False
    try:
        t.enter_raw_repl()
        entered = True
        require(t.eval("__import__('machine').unique_id().hex()") == args.uid, "Wrong board")
        if args.log_backup:
            dest = args.log_backup / app
            dest.mkdir(mode=0o700, parents=True)
            run("from picoware.system.storage import Storage\nsd=Storage()\nassert sd.mount_vfs()")
            for filename in ("log.txt", "log_old.txt"):
                path = "/sd/picoware/"+filename
                if t.fs_exists(path):
                    data = t.fs_readfile(path, chunk_size=1024)
                    (dest/filename).write_bytes(data)
                    require(hashlib.sha256((dest/filename).read_bytes()).digest() ==
                            t.fs_hashfile(path, "sha256", 1024), "Log backup failed")
                    print("Verified log backup", filename, len(data), flush=True)
            t.enter_raw_repl()
            require(t.eval("__import__('machine').unique_id().hex()") == args.uid, "Wrong board")
        run("""import sys, machine, os, gc
from time import ticks_us, ticks_diff, sleep_ms
from picoware.system.boards import BOARD_ID, BOARD_PICOCALC_PICO_2W
assert BOARD_ID == BOARD_PICOCALC_PICO_2W
print('PicoCalc', BOARD_ID, os.uname(), sys.implementation)
from picoware.system.view_manager import ViewManager
""")
        if args.budget:
            run("""from picoware.applications import desktop
from picoware.system.view import View
alerts = []
class Offline(ViewManager):
    @property
    def has_wifi(self):
        return False
    def alert(self, message, back=False):
        print('ALERT', message)
        alerts.append(message)
        return False
class Quiet(Offline):
    @property
    def audio(self):
        return None
vm = Offline() if %r else Quiet()
""" % args.speaker)
        elif args.silent:
            run("""class Silent(ViewManager):
    @property
    def audio(self):
        return None
vm = Silent()
""")
        else:
            run("vm = ViewManager()")
        run("""assert vm.storage.mount_vfs()
sd = os.statvfs('/sd')
gc.collect()
print('Before', machine.freq(), vm.draw.size.x, vm.draw.size.y, vm.draw.get_mode(), gc.mem_free())
""")
        require(t.eval("sd[0]*sd[4]") > sum(map(len, bundle.values())) + 1048576, "Low SD space")
        require(t.fs_isdir("/sd/picoware/apps/games"), "No games directory")
        paths = files+[base+".py", "/sd/picoware/apps/"+app+".mpy", "/sd/picoware/apps/"+app+".py"]
        require(not any(t.fs_exists(f) for f in paths), "Occupied slot")
        created = True
        for path, data in bundle.items():
            t.fs_writefile(path, data, chunk_size=1024)
            digest = hashlib.sha256(data)
            require(t.fs_hashfile(path, "sha256", 1024) == digest.digest(), "SD verification failed")
            print("Verified", path, len(data), digest.hexdigest(), flush=True)
        if args.budget:
            measure_budget(args, app, run)
            return
        run("""gc.collect()
print('Before load', gc.mem_free())
start_us = ticks_us()
assert vm.create_view("picoware/apps/games/%s") and vm.current_view.active
elapsed = ticks_diff(ticks_us(), start_us)
game = sys.modules['%s']
gc.collect()
print('Loaded us', elapsed, machine.freq(), vm.draw.get_mode(), gc.mem_free())
""" % (app, app))
        if name in ("King", "KingRebuilt"):
            run(Path(__file__).with_name("creator_inputs.py").read_text())
            if name == "King":
                run("controls()", 120)
                require(t.fs_exists(base+save), "Missing test save")
                run(Path(__file__).with_name("king_input_cycles.py").read_text(), 180)
                return
            if args.king_timing:
                run(Path(__file__).with_name("king_io.py").read_text())
                run("controls(measure_io)")
                require(t.fs_exists(base+save), "Missing test save")
                return
            run("controls()")
            for ending in ("human", "bones", "bird"):
                keys = bytes(json.loads((args.packages/(ending+".json")).read_text()))
                require(keys and max(keys) < 8, "Unexpected input")
                run("route(%r, %r, %r)" % (ending, keys, args.full), 240)
        elif name == "Relay":
            run(Path(__file__).with_name("relay_route.py").read_text())
            run("relay(game, vm)")
            run("game.stop(vm)")
        elif name == "Village":
            suite = Path(__file__).with_name("village_sim.py").read_text().split("assert game.start(vm)", 1)[1]
            run(suite.replace("vm.button =", "vm._button ="), 120)
        else:
            suite = Path(__file__).with_name("mixed_sim.py").read_text().split("assert game.start(vm)", 1)[1]
            run(suite.replace("vm.button =", "vm._button ="), 120)
        if name != "Village":
            require(t.fs_exists(base+save), "Missing test save")
    finally:
        try:
            if created:
                t.exec("gc.collect()")
                for path in files:
                    if t.fs_exists(path):
                        t.fs_rmfile(path)
                require(not any(t.fs_exists(f) for f in files), "Check temporary slot "+base)
                print("Verified removal", flush=True)
        finally:
            try:
                if entered:
                    t.exit_raw_repl()
                    time.sleep(.15)
                    t.serial.write(b"\x04")
                    time.sleep(15 if args.budget else 12)
                    lines = t.serial.read(t.serial.in_waiting).decode("utf-8", "replace").splitlines()
                    print("Restart", [line[:148] for line in lines if any(s in line.lower() for s in
                          ("reboot", "picoware", "desktop", "launcher", "traceback", "error", "viewmanager"))][-8:])
            finally:
                t.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("packages", type=Path)
    parser.add_argument("--port", required=True)
    parser.add_argument("--uid", required=True)
    parser.add_argument("--temporary-sd", action="store_true", required=True)
    parser.add_argument("--full", action="store_true", help="Draw every key and release in the extended replay")
    parser.add_argument("--log-backup", type=Path, help="Copy available Picoware logs before starting")
    parser.add_argument("--king-timing", action="store_true", help="Only run King controls, frame timing and Continue")
    parser.add_argument("--silent", action="store_true", help="Disable the speaker for King inputs, King timing or the Relay route")
    parser.add_argument("--speaker", action="store_true", help="Enable native audio for a Gem Trail or Beat Foundry budget run")
    parser.add_argument("--only", choices=["King", "KingRebuilt", "MoonVault", "Village", "Relay"])
    parser.add_argument("--budget", choices=["BeatFoundry","GemTrail","Beacon","LoadProbe","Sensors","RoadProbe"])
    args = parser.parse_args()
    if args.speaker and args.budget not in ("GemTrail", "BeatFoundry"):
        parser.error("--speaker requires --budget GemTrail or BeatFoundry")
    if args.only=="Relay" and (not args.silent or not args.log_backup):
        parser.error("Relay requires --silent and --log-backup")
    if args.only=="King" and args.full:
        parser.error("Use --only KingRebuilt for the extended replay")
    if args.silent and not args.king_timing and args.only not in ("King", "Relay"):
        parser.error("--silent requires --king-timing, --only King or --only Relay")
    if args.budget and (args.only or args.full or args.king_timing or not args.log_backup):
        parser.error("--budget requires --log-backup and is a standalone workload")
    if args.king_timing and (args.only != "KingRebuilt" or args.full):
        parser.error("--king-timing requires --only KingRebuilt and excludes --full")
    for name in ([args.budget or args.only] if args.budget or args.only else ("KingRebuilt", "MoonVault")):
        test(args, name)
