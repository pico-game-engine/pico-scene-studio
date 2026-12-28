"""MicroPython workload shared by budget_sim.py and creator_board.py.

The host supplies game, vm, fixture, music and effect. The two clips are
read from the exported Beacon game. No score or game source is rewritten.
"""
import gc
from time import ticks_us, ticks_diff, ticks_add


def key(code):
    if hasattr(game, "_player_run"):
        game.run(vm, (1, code, code) if code >= 0 else (3, last_key, -1))
    else:
        game.run(vm, code)


def tap(code):
    global last_key
    last_key = code
    key(code)
    key(-1)


def collect_free():
    gc.collect()
    return gc.mem_free()


def launch():
    start = ticks_us()
    assert game.start(vm)
    duration = ticks_diff(ticks_us(), start)
    if fixture == "GemTrail":
        tap(game.BUTTON_CENTER)
        assert game._mode == "walking"
    return duration


def sample(mode, timers=0, n=24):
    global last_key
    # Press and release travel through the game's input handler. No sleeps
    # or diagnostic prints in the sample. Time the release separately.
    tile = fixture == "GemTrail"
    probe = fixture == "LoadProbe"
    game._audio_action(vm, "stopMusic", "")
    game._audio_action(vm, "stopSound", "")
    if mode != "silent":
        game._audio_action(vm, "music", music)
    assert ("music" in game._tracks) == (mode != "silent")
    right, left = game.BUTTON_RIGHT, game.BUTTON_LEFT
    if probe:
        assert len(game._logic) == 136
        right = left = game.BUTTON_UP
        game._timers.clear()
        # Force equal fanout on every fourth press regardless of device speed.
        # Let the real event dispatcher run every action in each due timer.
        names = ["tick%d" % j for j in range(timers)]
        for j in range(12):
            game._counters["tick%d" % j] = 0
    frames = [0]*n
    low = collect_free()
    gap = missed = fx = tones = 0
    start = last = ticks_us()
    for i in range(n):
        last_key = left if i%2 else right
        if probe:
            before = game._x
            if i%4 == 0:
                deadline = game.ticks_ms()
                for name in names:
                    game._timers[name] = (deadline, 0)
        elif tile:
            before = game._player[0]
        else:
            before = game._heading
        now = ticks_us()
        if mode == "effects" and i%2 == 0:
            game._audio_action(vm, "sound", effect)
            fx += int("sound" in game._tracks)
        press = ticks_us()
        gap = max(gap, ticks_diff(press, last))
        key(last_key)
        last = ticks_us()
        frames[i] = ticks_diff(last, now)
        key(-1)
        gap = max(gap, ticks_diff(last, press))
        if probe:
            ok = abs(game._x-before-.19) < .001
        else:
            delta = game._player[0]-before if tile else game._heading-before
            ok = abs(delta-(-1 if i%2 else 1)*(1 if tile else .12)) < .001
        missed += int(not ok)
        if game._tone:
            tones += 1
        low = min(low, gc.mem_free())
    end = ticks_us()
    gap = max(gap, ticks_diff(end, last))
    total = ticks_diff(end, start)
    frames.sort()
    post = collect_free()
    print("sample", fixture, mode, "timers", timers, "n", n, "total_us", total,
          "median_us", (frames[n//2-1]+frames[n//2])//2, "p95_us", frames[(95*n-1)//100],
          "max_us", frames[-1], "gap_us", gap, "low", low, "post_gc", post,
          "missed", missed, "effects", fx, "tone_samples", tones)
    assert missed == 0 and fx == (n//2 if mode == "effects" else 0)
    if vm.audio is not None and mode != "silent":
        assert tones, "No native tone started"
    if probe:
        for j in range(12):
            assert game._counters["tick%d" % j] == (10*(n//4) if j < timers else 0)
    game._audio_action(vm, "stopSound", "")
    game._audio_action(vm, "stopMusic", "")


def sensors():
    global last_key
    assert len(game._models) == 1
    # Exercise each axis separately, then overlap all contacts for one burst.
    for props, subscriptions, rules in ((1,1,1),(4,1,1),(8,1,1),(1,4,1),(1,8,1),
                                         (1,1,4),(1,1,8),(8,8,1)):
        game._x = -6
        game._load_room(game.ENTRY, vm)
        for i in range(1,props):
            game._actor("spawn", 0, "0,0")
        assert len(game._models) == props
        for j in range(1, subscriptions):
            event = "watch:0|enter||%d|0|0|0|0|0" % (200+j)
            game._subscribe(event)
            game._logic.append([event,"always","","add","hit%d=1" % j])
        for j in range(1, rules):
            game._logic.append([game._logic[1][0],"always","","add","hit%d=1" % j])
        game._index_rules(game._logic)
        game._counters.clear()
        frames = [0]*24
        low = collect_free()
        gap = 0
        start = last = ticks_us()
        for i in range(12):
            game._x = -1.5 if i%2 == 0 else -6
            last_key = game.BUTTON_RIGHT if i%2 == 0 else game.BUTTON_LEFT
            press = ticks_us()
            key(last_key)
            release = ticks_us()
            key(-1)
            frames[2*i] = ticks_diff(release, press)
            frames[2*i+1] = ticks_diff(ticks_us(), release)
            gap = max(gap, ticks_diff(press, last), frames[2*i])
            last = release
            low = min(low, gc.mem_free())
            for j in range(max(subscriptions, rules)):
                assert game._counters["hit%d" % j] == props*(1+i//2)
            assert not game._pending_props
        end = ticks_us()
        frames.sort()
        print("contacts", props, subscriptions, rules, "actions", 6*props*subscriptions*rules,
              "total_us", ticks_diff(end,start), "median_us", (frames[11]+frames[12])//2,
              "p95_us", frames[22], "max_us", frames[-1], "gap_us", max(gap,ticks_diff(end,last)),
              "low", low, "post_gc", collect_free())
        if props > 1:
            game._actor("destroy",1,"")
            assert 1 in game._hidden
            game._actor("spawn",0,"0,0")
            assert 1 not in game._hidden and len(game._models) == props


def transitions():
    if fixture == "Beacon":
        start = ticks_us()
        tap(game.BUTTON_CENTER)
        print("Lookout transition us", ticks_diff(ticks_us(), start))
        assert game._room.endswith("Lookout.picoscene")
        for i in range(18):
            tap(game.BUTTON_UP)
        assert game._counters["$beacon"] == 2 and game._rt.machines[1][1] == "taken"
    elif fixture == "RoadProbe":
        assert len(game._pages) == 1003
        for x, z, slot in ((-406.5,-406.5,3),(349.5,349.5,993),(-406.5,-406.5,3)):
            start = ticks_us()
            game._x, game._z = x, z
            game._stream()
            game._draw(vm.draw)
            assert game._blocked(x,z)
            elapsed = ticks_diff(ticks_us(), start)
            assert slot in game._pages.live and len(game._pages.live) < 10
            assert (993 if slot == 3 else 3) not in game._pages.live
            print("jump", slot, "us", elapsed, "active", len(game._pages.live), "post_gc", collect_free())
    elif fixture == "GemTrail":
        for step in "RRRRDDRRLLDDDDRLLLLLUUUR":
            tap(getattr(game, "BUTTON_"+{"R":"RIGHT","L":"LEFT","U":"UP","D":"DOWN"}[step]))
        assert game._mode == "won" and game._score == 4


def budget(speaker=False):
    assert (vm.audio is not None) == speaker
    print("fixture", fixture, "speaker", speaker, "stream", game._sd_stream, "heap", collect_free())
    if fixture == "Sensors":
        sensors()
    elif fixture != "RoadProbe":
        for mode in ("silent", "music", "effects"):
            game.stop(vm)
            elapsed = launch()
            print("start_us", elapsed, "post_gc", collect_free(), "mode", mode)
            if fixture == "LoadProbe" and mode == "silent":
                for count in (0, 4):
                    sample(mode, count)
            sample(mode, 12 if fixture == "LoadProbe" else 0)
    transitions()
    heaps = [0]*10
    for i in range(10):
        game.stop(vm)
        launch()
        heaps[i] = collect_free()
        if fixture == "RoadProbe":
            print("restart", i+1, heaps[i])
    print("restart_heap", fixture, heaps)
