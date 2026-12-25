"""Run in STUDIO_SHARED_CAPTURE with the Picoware simulator and its root as argv[1]."""
import sys

root = sys.argv[1]
sys.path.insert(0, root + "/src/MicroPython")
sys.path.insert(0, root + "/simulator/hardware")
sys.path.append(".")
sys.path.append("sd/picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw


class Speaker:
    def play_note(self, note):
        if note.left_frequency:
            heard.append(note.left_frequency)


class VM:
    draw = Draw()
    button = -1
    audio = Speaker()


vm = VM()
for name, first in (("together", [784, 1047]), ("apart", [440, 523])):
    game = __import__("Game_" + name)
    now = 10000
    game.ticks_ms = lambda: now
    heard = []
    vm.button = -1
    assert game.start(vm)
    try:
        if hasattr(game, "FLOW"):
            vm.button = game.BUTTON_CENTER
            game.run(vm)
            vm.button = -1
            game.run(vm)
        for room, expected in (("scenes/main.picoscene", first), ("scenes/second.picoscene", [784, 1047])):
            game._load_room(room, vm)
            heard = []
            door = next(row[0] for row in game._logic if row[0].startswith("success:"))
            game._trigger(vm, door)
            now += 80
            game._tick_audio(vm)
            assert heard == expected, (room, heard)
            print(name, room, door, heard)
    finally:
        game.stop(vm)

import levels

heard = []
vm.button = -1
assert levels.start(vm)
try:
    for name in ("n1", "n2"):
        levels._visit(vm, name)
        assert levels._music == "Chorus|125|784,1047", levels._music
        print(name, levels._music)
finally:
    levels.stop(vm)
