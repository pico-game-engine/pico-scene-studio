"""Replay the desktop schedule through the exported SD player's input handler."""
import json
import sys

root = sys.argv[1]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw
import Replay as game


class Speaker:
    def play_note(self, note):
        if note.left_frequency:
            heard.append(note.left_frequency)


class VM:
    draw = Draw()
    button = -1
    audio = None


# Observe resolved operands after condition evaluation, before each action.
resolve = game._rule_operand
def recorded(action, arg, instance):
    value = resolve(action, arg, instance)
    detail = value[0] if action == "cutscene" else value.split("|")[0] if action == "sound" else value
    actions.append(action+" "+detail)
    return value


game._rule_operand = recorded
vm = VM()
game.ticks_ms = lambda: now
with open("inputs.json") as f:
    inputs = json.load(f)
for mode in ("silent", "speaker"):
    vm.audio = Speaker() if mode == "speaker" else None
    now = 10000
    heard = []
    trace = []
    try:
        for ms, key in inputs:
            actions = []
            now += ms
            if key == "start":
                assert game.start(vm)
            else:
                button = -1 if key == "idle" else getattr(game, "BUTTON_"+key.upper())
                vm.button = button
                game.run(vm)
                if button >= 0:
                    vm.button = -1
                    game.run(vm)
            trace.append(dict(key=key, ms=ms, actions=actions, room=game._room,
                              counters=dict(game._counters), message=game._message,
                              bag={i:game._quantity(game._inventory,i) for i in game._inventory},
                              cut=game._rt.cut[0] if game._rt.cut else ""))
    finally:
        game.stop(vm)
    assert heard == ([440] if vm.audio else []), heard
    with open(mode+".json", "w") as f:
        f.write(json.dumps(trace))
