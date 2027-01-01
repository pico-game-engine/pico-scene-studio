# Executed in a disposable SD root by the Picoware desktop MicroPython build.
import sys
root, name = sys.argv[1:3]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
gc.threshold(32768)
gc.collect()
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw
gc.collect()


class Speaker:
    volume = 60

    def play_note(self, note):
        pass


class VM:
    draw = Draw()
    button = -1
    audio = Speaker()


replay_route(VM(), __import__(name), ROUTE)
