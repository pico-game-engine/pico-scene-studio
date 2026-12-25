# App name, build hash, bounded input sequence and temporary filename come from Studio.
import gc, sys, time, hashlib, json, binascii
from picoware.system.boards import BOARD_ID, BOARD_PICOCALC_PICO_2W
from picoware.system.view_manager import ViewManager
from picoware.system import buttons


def verify(vm):
    apps = "picoware/apps/"
    base = apps+"games/"+APP
    if APP in sys.modules:
        raise ValueError("Game is already loaded")
    for suffix in (".py", ".mpy"):
        if vm.storage.exists(apps+APP+suffix) or (suffix!=EXT and vm.storage.exists(base+suffix)):
            raise ValueError("A different app may shadow the game")
    for suffix, expected in ((EXT, MODULE_HASH), (".dat", DATA_HASH)):
        digest = hashlib.sha256()
        with open("/sd/"+base+suffix, "rb") as f:
            while True:
                chunk = f.read(1024)
                if not chunk:
                    break
                digest.update(chunk)
        if digest.digest().hex() != expected:
            raise ValueError("Installed "+suffix+" differs from this build")


def capture(vm):
    if vm.storage.exists(SHOT):
        raise ValueError("Temporary screenshot already exists")
    try:
        vm.draw.screenshot(SHOT)
        with open("/sd/"+SHOT, "rb") as f:
            while True:
                data = f.read(384)
                if not data:
                    break
                print("STUDIO_BMP", binascii.b2a_base64(data).strip().decode())
    finally:
        if vm.storage.exists(SHOT):
            vm.storage.remove(SHOT)


def test():
    if BOARD_ID != BOARD_PICOCALC_PICO_2W:
        raise ValueError("Select a PicoCalc Pico 2 W")
    vm = ViewManager()
    if not vm.storage.mount_vfs():
        raise OSError('Could not mount the SD card')
    verify(vm)
    gc.collect()
    before = gc.mem_free()
    start = time.ticks_ms()
    if not vm.create_view("picoware/apps/games/"+APP) or not vm.current_view.active:
        raise ValueError("AppLoader could not start the installed game")
    load = time.ticks_diff(time.ticks_ms(),start)
    game = sys.modules[APP]
    count = total = slow = held = 0
    for key,ms in STEPS:
        button = -1 if key=="WAIT" else getattr(buttons,"BUTTON_"+key)
        start = time.ticks_ms()
        while True:
            vm._button = button
            t = time.ticks_ms()
            game.run(vm)
            cost = time.ticks_diff(time.ticks_ms(),t)
            count += 1
            total += cost
            slow = max(slow,cost)
            if button!=-1 and ms:
                held = max(held,cost)
            if time.ticks_diff(time.ticks_ms(),start)>=ms:
                break
            time.sleep_ms(10)
        if button!=-1:
            vm._button = -1
            game.run(vm)
    gc.collect()
    info = dict(loadMs=load,freeBefore=before,freeBytes=gc.mem_free(),frames=count,
                maxMs=slow,heldMaxMs=held,meanMs=total//max(count,1),mode=vm.draw.get_mode(),
                screen=(getattr(game,"_screen",None) or {}).get("kind","level"),
                room=getattr(game,"_room",""),counters=getattr(game,"_counters",{}))
    print("STUDIO_PLAY",json.dumps(info))
    if SHOT:
        capture(vm)
    game.stop(vm)
    print("STUDIO_DONE",EXPECTED)


test()
