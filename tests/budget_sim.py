"""Run from an isolated extraction of a budget fixture or BeatFoundry package.

Pass --speaker to exercise the simulator's Audio implementation with
muted output before a native Gem Trail or Beat Foundry speaker check.
"""
import sys
import json
import gc
root, fixture = sys.argv[1:3]
rhythm = fixture == "BeatFoundry"
suite = "foundry_budget.py" if rhythm else "runtime_budget.py"
with open(sys.argv[0].rsplit("/",1)[0]+"/"+suite) as f:
    exec(f.read())
gc.collect()
sys.path.insert(0,root+"/src/MicroPython")
sys.path.insert(0,root+"/simulator/hardware")
sys.path.insert(0,"picoware/apps/games")
import sim_runtime
sim_runtime.configure(root,".","",1,"picocalc-pico2w",0,True,False,False,False,"",
                      _network_mode="offline", _audio_mode="silent")
# Exclude the simulator's rolling list of 256 text assertions from the
# restart heap comparison. This leaves real text drawing enabled.
sim_runtime.note_text = lambda text: None
from picoware.gui.draw import Draw

class VM:
    draw = Draw()
    button = -1
    audio = None

vm = VM()
speaker = "--speaker" in sys.argv[3:]
if speaker:
    assert fixture == "GemTrail" or rhythm
    from picoware.system.audio import Audio
    vm.audio = Audio()
if not rhythm:
    with open("picoware/apps/games/Beacon.dat","rb") as f:
        for row in f:
            if not row.startswith(b"#@clip "):
                break
            clip = json.loads(row[7:])[0]
            if clip.startswith("HomePort|"):
                music = clip
            if clip.startswith("Key|"):
                effect = clip
game = __import__("Game_BeatFoundry" if rhythm else fixture)


def compare_tiles():
    # Freeze the animation clock across each incremental and full draw.
    import hashlib
    clock = [10000]
    game.ticks_ms = lambda: clock[0]
    game.stop(vm)
    assert game.start(vm)
    buttons = {"C":"CENTER","R":"RIGHT","L":"LEFT","U":"UP","D":"DOWN"}
    for i, direction in enumerate("CRRRRDDRRLLDDDDRLLLLLUUURCRLLRR"):
        for button in (getattr(game, "BUTTON_"+buttons[direction]), -1):
            clock[0] += 80
            game.run(vm, button)
            actual = hashlib.sha256(vm.draw._buffer).digest()
            game._tile_view = None
            game._draw(vm)
            assert actual == hashlib.sha256(vm.draw._buffer).digest(), (i, button)
    print("Gem Trail matched full redraw on 62 frames")


assert game.start(vm)
try:
    budget(speaker)
    if fixture == "GemTrail":
        compare_tiles()
finally:
    game.stop(vm)
