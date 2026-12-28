"""MicroPython payload for creator_board.py. The board harness provides game and vm."""
from time import ticks_us, ticks_diff, sleep_ms
import gc

buttons = (0, 1, 2, 3, 4, game.BUTTON_ESCAPE, game.BUTTON_I, game.BUTTON_H, game.BUTTON_S)


def tap(key):
    button = buttons[key]
    game.run(vm, (1, button, button))
    game.run(vm, (3, button, -1))


def controls():
    g = game.adv_game
    for i in range(8):
        g.key(game.OK)
    for i in range(9):
        g.key(game.TICK)
    sound = g.shot.get("sound")
    game.adv_sound(vm)
    game.adv_sound(vm)
    print("Audio", vm.audio is not None, sound, g.heard)
    assert sound == "chime" and g.heard
    for i in range(8):
        g.key(game.TICK)
    tap(game.CANCEL)
    origin = g.x
    tap(game.RIGHT)
    assert g.x == origin+5
    left, right = game.LEFT, game.RIGHT
    idle = (0, 0, -1)
    game.run(vm, (1, left, left))
    assert g.x == origin
    sleep_ms(45)
    game.run(vm, idle)
    assert g.x == origin-5
    game.run(vm, (1, right, right))
    assert g.x == origin
    game.run(vm, (3, left, -1))
    game.run(vm, (3, right, -1))
    stopped = g.x
    sleep_ms(70)
    game.run(vm, idle)
    assert g.x == stopped and not game._down
    print("Injected tap, held repeat, reverse and release passed")
    events = ((1, left, left), (1, right, right))
    releases = ((3, left, -1), (3, right, -1))
    frames = [0]*60
    presses = [0]*60
    gc.collect()
    for i in range(60):
        start = ticks_us()
        g.key(game.TICK)
        game.adv_paint(vm.draw)
        frames[i] = ticks_diff(ticks_us(), start)
        event = events[i%2]
        start = ticks_us()
        game.run(vm, event)
        presses[i] = ticks_diff(ticks_us(), start)
        game.run(vm, releases[i%2])
    assert g.x == stopped
    for label, samples in (("Frame", frames), ("Press", presses)):
        samples.sort()
        print(label, "us n min mean p95 max", len(samples), samples[0], sum(samples)//60, samples[56], samples[-1])
    game.stop(vm)
    assert game.start(vm)
    for key in [game.OK, game.CANCEL]+[game.LEFT]*15+[game.OK,game.DOWN,game.OK,game.OK,game.OK,
                                                      game.SAVE, game.UP, game.OK, game.OK]:
        tap(key)
    g = game.adv_game
    assert "Wax" in g.flags
    saved = (g.room, g.x, g.y, g.flags)
    game.stop(vm)
    assert game.start(vm)
    tap(game.DOWN)
    tap(game.OK)
    g = game.adv_game
    assert not g.title and saved == (g.room, g.x, g.y, g.flags)
    print("Continue restored", saved)
    game.stop(vm)


def route(ending, keys, full):
    assert game.start(vm)
    g = game.adv_game
    rooms = 0
    start = ticks_us()
    for i, key in enumerate(keys):
        if full:
            tap(key)
        else:
            g.key(key)
            if not (rooms & (1 << g.room)) or g.intro == 8 or g.title:
                game.adv_paint(vm.draw)
        rooms |= 1 << g.room
        if i%250 == 249:
            print(ending, i+1, ticks_diff(ticks_us(), start)//1000, "ms", gc.mem_free())
    assert rooms == 255 and ending in g.flags and g.title and "trial" in g.flags and "complaints" in g.pages[-2]
    for i in range(32):
        if not g.pages:
            break
        if full:
            tap(game.OK)
        else:
            g.key(game.OK)
    assert not g.pages and g.mode == "title"
    gc.collect()
    print(ending, len(keys), "to finale and credits ms", ticks_diff(ticks_us(), start)//1000, "free", gc.mem_free())
    game.stop(vm)
