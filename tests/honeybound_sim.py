"""Run from an extracted Honeybound package, passing Picoware root and app module."""
import gc
import hashlib
import sys

root, name = sys.argv[1:3]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
# Collect temporary paths during SD seeding before the contiguous LCD allocation.
threshold = gc.threshold()
gc.threshold(32768)
gc.collect()
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw
from picoware.system.buttons import BUTTON_J
from picoware.system.audio import AudioNote
gc.collect()


class Speaker:
    volume = 60

    def play_note(self, note):
        pass


class VM:
    draw = Draw()
    button = -1
    audio = Speaker()


vm = VM()
gc.threshold(threshold)
game = __import__(name)
clock = 10000
last = -1
game.ticks_ms = lambda: clock
right, jump, enter = game.BUTTON_RIGHT, BUTTON_J, game.BUTTON_CENTER


def step(key=-1, ms=75):
    global clock, last
    clock = game.ticks_add(clock, ms)
    # Right stays down during the jump. Releasing J restores the held key.
    event = (1, key, key) if key >= 0 else (3, last, -1)
    if last == jump and key == right:
        event = (3, jump, -1)
    last = key
    game.run(vm, event)


def compare():
    # Compare cached RGB565 backgrounds with individual clipped paint spans.
    before = hashlib.sha256(vm.draw._buffer).digest()
    game._pico_tones = False
    game._tile_view = None
    game._draw(vm)
    game._pico_tones = True
    assert before == hashlib.sha256(vm.draw._buffer).digest()


def advance_to(timer, early=0):
    wait = game.ticks_diff(game._timers[timer][0], clock) - early
    while wait > 100:
        step(-1, 100)
        wait -= 100
    step(-1, wait)


def attack(cue, strike, leap, damage):
    advance_to(cue)
    assert ("JUMP!" if strike == "Sting" else "STAY LOW!") in game._hud["Alarm"]
    advance_to(strike, 450)
    assert not game._counters["Open"] and "Wing" not in game._hud
    flight = game._flight_cells(game._motion["flight"])
    assert flight[5] == (-3 if strike == "Sting" else -2)
    if leap:
        step(enter)
    advance_to(strike, 20)
    hp = game._hp
    step(-1, 20)
    assert game._hp == hp-damage and not game._motion["shake"]
    if strike == "Sting":
        assert game._flight_cells(game._motion["flight"])[4:] == (-2, 0)
    assert "Alarm" not in game._hud and "Wave0" in game._hud
    if damage:
        assert game._motion["pose"] == "interact"
        assert game._player_frame(clock) == 6
        step(-1, 95)
        assert game._player_frame(clock) == 0
    advance_to("Clear")
    assert "Wave0" not in game._hud


def boss():
    assert game.GAME["title"] == "Royal Apiary"
    assert game._counters["QueenHP"] == 4 and "music" in game._tracks
    attack("Buzz", "Sting", False, 18)
    attack("Wings", "Gust", False, 0)
    attack("Buzz", "Sting", True, 0)
    attack("Wings", "Gust", True, 18)
    # Enter the wing from the side, then jump up through it. Neither hits.
    game._visit(vm, "n9")
    for key in [right]*4 + [-1]*3 + [enter] + [-1]*8:
        step(key)
    assert game._hp < 100 and game._counters["QueenHP"] == 4
    game._visit(vm, "n9")
    attack("Buzz", "Sting", True, 0)
    advance_to("Return")
    assert game._counters["Open"] and "LEFT" in game._hud["Wing"]
    hits = []
    for key in [enter]+[-1]*3+[right]*13+[game.BUTTON_LEFT]*11+[right]*10:
        step(key)
        if game._mode == "walking":
            compare()
        hp = game._counters["QueenHP"]
        if hp != 4-len(hits):
            hits.append(hp)
            dx = game._flight_cells(game._motion["flight"])[4]
            assert game._player[0]-dx in ((2, 3) if hp % 2 else (6, 7))
        if game._mode == "won":
            break
    assert hits == [3, 2, 1, 0] and game._mode == "won" and not game._failed
    print(game._ending, hits)
    step()
    step(enter)
    step()


def trail():
    assert game._screen["kind"] == "menu"
    step()
    step(enter)
    step()
    assert game._project_keys[enter] == game._project_keys[jump] == "Jump"
    step(game.BUTTON_UP)
    assert game._motion["ground"]
    step()
    for targets in ((6, 14, 22), (7, 13, 19, 26), (6, 12, 18, 24, 30),
                    (7, 13, 19, 25, 31, 37), (6, 12, 18, 24, 30, 36, 42)):
        gc.collect()
        assert game._mode == "walking" and "music" in game._tracks
        jumps = 0
        channels = set()
        fractional = False
        for i in range(160):
            key = right
            if (game._motion["ground"] and jumps < len(targets)
                    and targets[jumps]-2 <= game._player[0] < targets[jumps]):
                key = jump
                jumps += 1
            step(key)
            for actor in game._actors:
                assert game._blocked_cell(actor[0], 9), actor
            assert not game._motion["shake"]
            if game._tone:
                channels.add(game._tone[0])
            if game._mode == "won":
                break
            camera = game._camera[0]
            fractional |= int(camera) != camera
            if i % 7 == 3:
                compare()
        assert game._mode == "won" and not game._failed
        assert fractional and jumps == len(targets) and channels == {"music", "sound"}, (fractional, jumps, channels)
        print(game._ending, jumps, "jumps")
        step()
        step(enter)
        step()

    boss()
    assert game._screen["kind"] == "over"
    for key in (enter, -1, game.BUTTON_DOWN, -1, enter, -1):
        step(key)
    assert game.GAME["title"] == "Royal Apiary" and game._flow_status == "Resumed"
    assert game._counters["QueenHP"] == 4
    game._visit(vm, "n1")
    for _ in range(40):
        step(jump if game._player[0] == 4 and game._motion["ground"] else right)
        if game._player[1] == 9:
            break
    assert game._player == (14, 9) and game._failed and game._mode == "won"
    step()
    step(enter)
    step()
    assert game._mode == "walking" and game._player == (1, 8)
    heights = []
    for hold in (1, 12):
        peak = 0
        for i in range(36):
            step(jump if i < hold else -1, 50)
            peak = max(peak, 8-game._player[1]-game._motion["r1"])
            if i and game._motion["ground"]:
                break
        assert game._motion["ground"]
        heights.append(peak)
        step()
    assert heights[1] > heights[0]+.5
    print("Tap and hold heights", heights)


assert game.start(vm)
try:
    trail()
finally:
    game.stop(vm)
