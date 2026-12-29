"""Run from the two unzipped games' directory with Picoware simulator MicroPython."""
import sys

root = sys.argv[1]
sys.path.insert(0, root + "/src/MicroPython")
sys.path.insert(0, root + "/simulator/hardware")
sys.path.append(".")
sys.path.append("picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw


class VM:
    draw = Draw()
    button = -1
    audio = None


vm = VM()


def play(game):
    events = []
    audio = game._audio_action

    def trace(manager, action, arg, trigger=""):
        events.append(action)
        return audio(manager, action, arg, trigger)

    def press(key):
        vm.button = key
        game.run(vm)
        vm.button = -1
        game.run(vm)

    game._audio_action = trace
    assert game.start(vm)
    try:
        game.run(vm)
        press(game.BUTTON_CENTER)
        if hasattr(game, "_score"):
            keys = dict(R=game.BUTTON_RIGHT, L=game.BUTTON_LEFT, D=game.BUTTON_DOWN, U=game.BUTTON_UP)
            for direction in "RRRRDDRRLLDDDDRLLLLLUUUR":
                press(keys[direction])
            assert game._score == 4 and game._mode == "won"
            assert events == ["music"] + ["sound"] * 4 + ["stopMusic"], events
            press(game.BUTTON_CENTER)
            assert game._score == 0 and events.count("music") == 2
            print("Gem Trail won and restarted", events)
        else:
            assert not game._inventory and events == ["sound"], events
            for _ in range(5):
                if "Brass Key" in game._inventory:
                    break
                press(game.BUTTON_UP)
            assert "Brass Key" in game._inventory
            press(game.BUTTON_CENTER)
            assert game._room == "scenes/second.picoscene" and events == ["sound", "sound"], events
            print("Key and Door denied, unlocked and entered", game._room, events)
    finally:
        game.stop(vm)
        game._audio_action = audio


import Game_tiles
play(Game_tiles)
import Game_keydoor
play(Game_keydoor)
