"""Run in the unzipped PicoCalc package using Picoware simulator MicroPython.

Arguments are the Picoware root, module stem and rebuild_king.py output folder.
Use an isolated extraction for the save test. Pass full as a fourth argument
for every LCD swap. Otherwise render each new room, the spell and the finales.
"""
import gc
import json
import sys
from time import ticks_ms, ticks_diff

root, name, routes = sys.argv[1:4]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw


class VM:
    draw = Draw()
    button = -1
    audio = None


vm = VM()
game = __import__(name)
buttons = (0, 1, 2, 3, 4, game.BUTTON_ESCAPE, game.BUTTON_I, game.BUTTON_H, game.BUTTON_S, game.BUTTON_L)


def tap(key):
    game.adv_run(vm, buttons[key])
    game.adv_run(vm, -1)


for ending in ("human", "bones", "bird"):
    with open(routes+"/"+ending+".json") as f:
        keys = json.load(f)
    assert game.start(vm)
    g = game.adv_game
    try:
        assert g.title and not g.info["king"] and g.story["classic"]
        rooms = set()
        start = ticks_ms()
        words = pages = moves = 0
        for i, key in enumerate(keys):
            if i % 250 == 0:
                print(ending, i, g.room, ticks_diff(ticks_ms(), start))
            if key == game.OK and g.pages:
                pages += 1
                words += len(g.line()[1].split())
            if key < 4 and not g.menu:
                moves += 1
            if "full" in sys.argv[4:]:
                tap(key)
            else:
                g.key(key)
                if g.room not in rooms or g.intro == 8 or g.title:
                    game.adv_paint(vm.draw)
                else:
                    g.motion()
            rooms.add(g.room)
        assert ending in g.flags and g.title and "trial" in g.flags and "complaints" in g.pages[-2]
        assert len(rooms) == 8
        for i in range(32):
            if not g.pages:
                break
            words += len(g.line()[1].split())
            pages += 1
            tap(game.OK)
        assert not g.pages and g.mode == "title"
        gc.collect()
        print(ending, len(keys), "inputs", pages, "pages", words, "words", moves, "walk steps",
              ticks_diff(ticks_ms(), start), "ms", gc.mem_free(), "free")
    finally:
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
print("Continue after a full restart", saved)
game.stop(vm)
