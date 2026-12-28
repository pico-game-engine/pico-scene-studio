"""Run the generated village from an extracted SD package in the Picoware simulator."""
import sys

root, name = sys.argv[1:3]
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
assert game.start(vm)

import gc
from time import ticks_ms, ticks_diff


def tap(button):
    vm.button = button
    game.run(vm, button)
    vm.button = -1
    game.run(vm, -1)


try:
    gc.collect()
    print("Village", len(game._objects), "objects", len(game._billboards), "billboards", gc.mem_free(), "free")
    assert len(game._objects) == 13 and len(game._billboards) == 11
    assert any(sprite[2] == 2 and sprite[1] == 4 for sprite in game._sprites.values())
    if "--capture" in getattr(sys,"argv",()):
        vm.draw._screenshot_host("village.bmp")
    assert not game._inventory
    tap(game.BUTTON_CENTER)
    assert game._inventory == {"Pass"}
    start = ticks_ms()
    for step in range(13):
        tap(game.BUTTON_UP)
    print("13 forward taps ms", ticks_diff(ticks_ms(), start), "at", game._x, game._prompt)
    assert game._x > -4 and "Show pass" in game._prompt
    tap(game.BUTTON_CENTER)
    assert game._inventory == {"Pass", "Seal"}
    tap(game.BUTTON_RIGHT)
    assert game._heading > 0
    tap(game.BUTTON_LEFT)
    gc.collect()
    print("Pass, movement, guard and seal verified", gc.mem_free(), "free")
finally:
    game.stop(vm)
gc.collect()
print("Exited", gc.mem_free(), "free")
