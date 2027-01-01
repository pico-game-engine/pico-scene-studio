# Shared by the simulator and the verified installed app. Only the host knows
# checkpoint labels. Four bytes per step keep the replay small on PicoCalc.
import time, gc, json, binascii


def route_point(game, now):
    screen = game._screen
    if screen["kind"] != "level":
        return {"kind": screen["kind"], "choice": game._choice}
    x, y = game._player
    m = game._motion
    dx, dy = m["r0"], m["r1"]
    if dx and game._blocked_cell(x+(1 if dx > 0 else -1), y):
        dx = 0
    if dy and game._blocked_cell(x, y+(1 if dy > 0 else -1)):
        dy = 0
    timers = {}
    for key, timer in game._timers.items():
        timers[key] = time.ticks_diff(timer[0], game.ticks_ms())
    return {"kind": "level", "room": screen["scene"], "save": game._flow_status,
            "position": [x+dx, y+dy], "camera": game._camera[:2] if game._camera else [0, 0],
            "hp": game._hp, "score": game._score, "grounded": bool(m["ground"]),
            "counters": game._counters, "timers": timers,
            "actions": [game._down] if game._down else [],
            "outcome": ("failed" if game._failed else "won") if game._mode == "won" else "paused" if getattr(game,"_pause_at",None) is not None else "playing"}


def replay_route(vm, game, steps):
    slots = {}
    now = 10000
    started = time.ticks_ms()
    previous = -1
    count = 0
    trace = RouteProfile() if "RouteProfile" in globals() else None

    def write(path, data):
        slots[path] = json.dumps(data)

    def read(path):
        if path not in slots:
            raise OSError(2)
        return json.loads(slots[path])

    delete = getattr(game,"_delete_save",None)
    if delete:
        game._delete_save = lambda path: slots.pop(path,None)
    original = game.ticks_ms, game._write_save, game._read_save
    try:
        # Install before start, even when the opening level has a checkpoint.
        game.ticks_ms = lambda: now
        game._write_save, game._read_save = write, read
        gc.collect()
        if not game.start(vm):
            raise ValueError("Game could not start")
        edges = hasattr(game, "_key_frame")
        if trace:
            trace.attach(game)
        for i in range(0, len(steps), 4):
            key, ms = steps[i]-1, steps[i+1]
            for tick in range(steps[i+2]):
                event = 0 if previous == key else (3 if key < 0 else 1)
                previous = key
                now = time.ticks_add(now, ms)
                button = key if event == 1 else -1
                value = (event, 0, button) if edges else button
                if trace:
                    t = time.ticks_us()
                game.run(vm, value)
                if trace:
                    dt = time.ticks_diff(time.ticks_us(), t)
                    trace.tick(dt, tick+1 == steps[i+2] and (steps[i+3] or i+4 == len(steps)))
                count += 1
                if count % 32 == 0:
                    print("STUDIO: Replay tick", count)
                    time.sleep_ms(1)
            if steps[i+3]:
                if not trace:
                    gc.collect()
                print("STUDIO_POINT", json.dumps(route_point(game, now)))
    finally:
        try:
            if trace:
                trace.detach(game)
            game.stop(vm)
        finally:
            game.ticks_ms, game._write_save, game._read_save = original
            if delete:
                game._delete_save = delete
            slots.clear()
            gc.collect()
    if slots or (game.ticks_ms, game._write_save, game._read_save) != original:
        raise ValueError("Replay cleanup failed")
    print("STUDIO_PLAY", json.dumps({"ticks": count, "cleanup": True,
          "elapsedMs": time.ticks_diff(time.ticks_ms(), started)}))
