# App name, build hash, bounded input sequence and temporary filename come from Studio.
import gc, sys, time, hashlib, json, binascii
from picoware.system.boards import BOARD_ID, BOARD_PICOCALC_PICO_2W
from picoware.system.view_manager import ViewManager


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


def desktop_manager():
    from picoware.applications import desktop
    from picoware.system.view import View

    # Background update prompts are modal. Isolate the test desktop from
    # network checks without answering a prompt or changing saved settings.
    class OfflineManager(ViewManager):
        @property
        def has_wifi(self):
            return False

    vm = OfflineManager()
    vm.add(View("desktop_view", desktop.run, desktop.start, desktop.stop), True)
    if not vm.current_view.active or vm.current_view.name != "desktop_view":
        raise RuntimeError("Could not start Picoware desktop")
    return vm


def check_return(vm, game):
    from picoware.system.buttons import BUTTON_BACK
    if vm._stack_depth != 1 or vm.current_view.name != APP:
        raise RuntimeError("Expected the game above the desktop")
    t = time.ticks_ms()
    if hasattr(game, "_key_frame"):
        game.run(vm, (1, BUTTON_BACK, BUTTON_BACK))
    else:
        vm._button = BUTTON_BACK
        vm.current_view.run(vm)
    vm.reset_input()
    elapsed = time.ticks_diff(time.ticks_ms(), t)
    for i in range(30):
        if (not vm.run() or vm._stack_depth or not vm.current_view.active
                or vm.current_view.name != "desktop_view"):
            raise RuntimeError("Back did not return to an active desktop")
        time.sleep_ms(100)
    return elapsed


def slot_digest(path):
    digest = hashlib.sha256()
    try:
        f = open(path, "rb")
    except OSError as error:
        if error.args[0] == 2:
            return None
        raise
    with f:
        while True:
            data = f.read(512)
            if not data:
                return digest.digest()
            digest.update(data)


def test():
    if BOARD_ID != BOARD_PICOCALC_PICO_2W:
        raise ValueError("Select a PicoCalc Pico 2 W")
    vm = desktop_manager() if CHECK_BACK else ViewManager()
    if not vm.storage.mount_vfs():
        raise OSError('Could not mount the SD card')
    verify(vm)
    if "ROUTE" in globals():
        game = vm.app_loader.load_app(APP, "games")
        if not game:
            raise ValueError("Cannot load verified game")
        path = game._flow_path()
        before = slot_digest(path)
        replay_route(vm, game, ROUTE)
        if slot_digest(path) != before:
            raise ValueError("Game Flow save changed")
        print("STUDIO_SLOT", "preserved" if before else "absent")
        print("STUDIO_DONE", EXPECTED)
        return
    gc.collect()
    before = gc.mem_free()
    start = time.ticks_ms()
    if not vm.create_view("picoware/apps/games/"+APP) or not vm.current_view.active:
        raise ValueError("AppLoader could not start the installed game")
    load = time.ticks_diff(time.ticks_ms(),start)
    game = sys.modules[APP]
    count = total = slow = held = 0
    edges = hasattr(game, "_key_frame")
    for button,ms in STEPS:
        # Send one down edge, then empty polls until the up edge. Repeating
        # vm._button every frame would hide a missing hold in the SD player.
        event = (1, button, button) if button >= 0 else (0, 0, -1)
        start = time.ticks_ms()
        while True:
            t = time.ticks_ms()
            if edges:
                game.run(vm, event)
                event = (0, 0, -1)
            else:
                vm._button = button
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
            if edges:
                game.run(vm, (3, button, -1))
            else:
                vm._button = -1
                game.run(vm)
    gc.collect()
    info = dict(loadMs=load,freeBefore=before,freeBytes=gc.mem_free(),frames=count,
                storageStreaming=getattr(game,"_sd_stream",False),
                maxMs=slow,heldMaxMs=held,meanMs=total//max(count,1),mode=vm.draw.get_mode(),
                screen=(getattr(game,"_screen",None) or {}).get("kind","level"),
                room=getattr(game,"_room",""),counters=getattr(game,"_counters",{}))
    if SHOT:
        capture(vm)
    if CHECK_BACK:
        # Keep the first session's counters even when stop clears the game.
        info["counters"] = dict(info["counters"])
        info["backMs"] = check_return(vm, game)
        del game
        gc.collect()
        if not vm.create_view("picoware/apps/games/"+APP) or not vm.current_view.active:
            raise RuntimeError("Relaunch failed")
        vm.current_view.run(vm)
        info["secondBackMs"] = check_return(vm, sys.modules[APP])
        info["desktopUpdates"] = 60
        info["relaunched"] = True
    else:
        game.stop(vm)
    print("STUDIO_PLAY",json.dumps(info))
    print("STUDIO_DONE",EXPECTED)


test()
