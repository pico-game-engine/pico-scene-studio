"""Run in the STUDIO_AUDIO_CAPTURE folder with the Picoware simulator's MicroPython."""
import sys
import sim_runtime
root = sys.argv[1]
sys.path.insert(0, root + "/src/MicroPython")
sys.path.insert(0, root + "/simulator/hardware")
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "")
from picoware.gui.draw import Draw
from picoware.system.audio import Audio
import GemAudio as game

played = []
now = 10000
game.ticks_ms = lambda: now


class Monitor(Audio):
    def play_note(self, note):
        played.append((note.left_frequency, note.duration_ms))
        return super().play_note(note)


class VM:
    draw = Draw()
    audio = Monitor()
    button = -1
    exited = False

    def back(self):
        self.exited = True


vm = VM()


def frame(key=-1, delay=25):
    global now
    now += delay
    vm.button = key
    game.run(vm)


assert game.start(vm)
frame(game.BUTTON_CENTER)
assert played == [(262, 125)]
for i in range(3):
    frame(game.BUTTON_RIGHT)
assert game._score == 1
assert played[-1] == (392, 60)
for i in range(12):
    frame(delay=60)
assert [n for n, ms in played if ms == 60] == [392,494,659,784,1047,1319,1568,1047,1319,1568,2093]
assert "sound" not in game._tracks
frame(delay=125)
assert played[-1] == (330, 125)
for direction in "RDDRRLLDDDDRLLLLLUUUR":
    frame({"R": game.BUTTON_RIGHT, "D": game.BUTTON_DOWN,
           "L": game.BUTTON_LEFT, "U": game.BUTTON_UP}[direction])
assert game._score == 4 and game._mode == "won"
for i in range(12):
    frame(delay=60)
assert played[-1] == (2093, 60) and not game._tracks
frame(game.BUTTON_CENTER)
assert game._score == 0 and played[-1] == (262, 125)
frame(game.BUTTON_BACK)
assert vm.exited
game.stop(vm)
vm.audio = None
assert game.start(vm)
frame(game.BUTTON_CENTER)
for i in range(3):
    frame(game.BUTTON_RIGHT)
assert game._score == 1
game.stop(vm)
print("Gem Audio passed music, priority, rest, resume, four pickups, restart, Back and silent play")
