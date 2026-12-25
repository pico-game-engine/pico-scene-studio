"""Run in STUDIO_ROUTE_CAPTURE with Picoware simulator MicroPython and its root as argv[1]."""
import sys

root = sys.argv[1]
sys.path.insert(0, root + "/src/MicroPython")
sys.path.insert(0, root + "/simulator/hardware")
sys.path.append(".")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw
import routed as game


class VM:
    draw = Draw()
    button = -1
    audio = None


class Notes:
    def play_note(self, note):
        if note.left_frequency:
            played.append(note.left_frequency)


vm = VM()
now = 10000
game.ticks_ms = lambda: now


def frame(key=-1, delay=20):
    global now
    now += delay
    vm.button = key
    game.run(vm)


for audio in (Notes(), None):
    vm.audio = audio
    played = []
    assert game.start(vm)
    try:
        frame(game.BUTTON_CENTER)
        for _ in range(3):
            frame(game.BUTTON_RIGHT)
        assert game._quantity(game._items, "Gold token") == 2
        assert game._counters["local.reward"] == 2
        assert game._message == "Bonus" and not game.GAME["sound"]
        frame(delay=80)
        frame(delay=80)
        assert played == ([784, 1047] if audio else [])
        assert "sound" not in game._tracks
    finally:
        game.stop(vm)
print("Routed reward passed with audio and silent playback")

# The second export opens on the level that received the saved group.
import callbacks as game

game.ticks_ms = lambda: now
assert game.start(vm)
try:
    frame(game.BUTTON_CENTER)
    assert game._counters == dict(result=1, code=1, observed=0, sent=1, paid=2), game._counters
    frame(delay=120)
    assert game._counters["coins"] == 1 and "wrong" not in game._counters
    frame(delay=120)
    assert game._counters["coins"] == 1 and not game._timers
finally:
    game.stop(vm)
print("Reused signal and timer handlers passed")
