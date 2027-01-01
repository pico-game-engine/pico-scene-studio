"""Run the packaged game using Picoware's PicoCalc MicroPython simulator."""
import gc
import hashlib
import sys

root = sys.argv[1]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
gc.threshold(32768)
gc.collect()
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw


class VM:
    draw = Draw()
    button = -1


vm = VM()
import Game_NeonHarbor as game
clock = 10000
game.ticks_ms = lambda: clock
assert game.start(vm)
layer = game.GAME["layer0"]
assert all(type(row) is bytes and len(row) == 16 for row in layer)
assert layer[-1][-1] == 255 and layer[12][7] == 0
assert game._player == (7, 12) and len(game._gems) == 7
first = hashlib.sha256(vm.draw._buffer).digest()
clock += 260
game.run(vm)
assert hashlib.sha256(vm.draw._buffer).digest() != first
# Fly to the last tile, then collect all rings and restart. A pickup must
# leave exactly the same pixels as a full repaint without visiting 256 cells.
paint = game._cell
calls = 0
def count_cell(*args):
    global calls
    calls += 1
    paint(*args)
game._cell = count_cell
for target in [(15, 15), (11, 14), (2, 14), (3, 8), (1, 2), (8, 5), (14, 1), (13, 10)]:
    for _ in range(32):
        x, y = game._player
        if (x, y) == target:
            break
        key = (game.BUTTON_RIGHT if x < target[0] else game.BUTTON_LEFT) if x != target[0] else (
            game.BUTTON_DOWN if y < target[1] else game.BUTTON_UP)
        clock += 140
        before = game._score
        calls = 0
        game.run(vm, key)
        game.run(vm, -1)
        if before != game._score and game._mode == "walking":
            assert calls < 40
            partial = hashlib.sha256(vm.draw._buffer).digest()
            game._tile_view = None
            game._draw(vm)
            assert partial == hashlib.sha256(vm.draw._buffer).digest()
    assert game._player == target
assert game._mode == "won" and game._score == 7
game.run(vm, game.BUTTON_CENTER)
assert game._player == (7, 12) and len(game._gems) == 7
game._validate_map()
assert len(game._recent_frames) <= 32
print("Neon Harbor: 255 IDs, animation, movement, collection, restart. Streaming:", game._sd_stream)
game.stop(vm)
