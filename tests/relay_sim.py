"""Boot an exported Relay game in the Picoware simulator."""
import sys
root, name = sys.argv[1:3]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw
from relay_route import relay


class VM:
    draw = Draw()
    button = -1
    audio = None


vm = VM()
game = __import__(name)
assert game.start(vm)
try:
    relay(game, vm)
finally:
    game.stop(vm)
