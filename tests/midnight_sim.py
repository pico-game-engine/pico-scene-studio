"""Replay a full six-chip run on the exported game using the PicoCalc simulator."""
import gc
import hashlib
import sys

root = sys.argv[1]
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
from picoware.system.buttons import BUTTON_I, BUTTON_J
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
import Game_MidnightRun as game
clock = 10000
last = -1
game.ticks_ms = lambda: clock
right, jump, enter = game.BUTTON_RIGHT, BUTTON_J, game.BUTTON_CENTER


def step(key=-1, ms=75):
    global clock, last
    clock = game.ticks_add(clock, ms)
    if key == last and key < 0:
        event = (0, 0, -1)
    elif key < 0:
        event = (3, last, -1)
    elif last in (jump, BUTTON_I) and key == right:
        event = (3, last, -1)
    else:
        # Model horizontal movement as one physical axis.
        event = (1, right if key == game.BUTTON_LEFT else key, key)
    last = key
    game.run(vm, event)


def district(length, jumps, pulses, corrections=()):
    keys = ["R"] * length
    for i in jumps:
        keys[i] = "J"
    for i in pulses:
        keys[i] = "I"
    for i, key in corrections:
        keys[i] = key
    return "".join(keys)


# Each position is a 75 ms tick. Boss routes need frequent direction changes.
routes = [
    district(370, [41, 80, 86, 121, 127, 154, 160, 197, 203, 236, 242, 288, 294, 327, 333, 347, 352],
             []),
    district(402, [32, 38, 68, 74, 110, 116, 140, 146, 176, 182, 224, 230, 268, 274, 325, 331, 363, 381, 386],
             [205, 400]),
    "JRRRRRJRR..LL..R.LL.JRRR..JR..R.....RR..JRRR..JRR..RR.....RR............LL..R.LLJRR.LLL.R.........LLL.",
    district(427, [36, 42, 77, 83, 97, 103, 122, 150, 156, 196, 202, 237, 243, 257, 263, 282, 331, 337, 370, 376, 395, 401, 412],
             [10, 75, 140], [(414, '.'), (415, 'L')]),
    district(436, [36, 42, 61, 67, 83, 89, 108, 155, 161, 202, 208, 240, 246, 260, 266, 285, 334, 340, 367, 373, 387, 392, 408, 414],
             [10, 140]),
    "JRRRRRJRRRR..RR.........LL..L.R.LL..RLL.R.........LJR...........RR...RR...RR..R....RR",
    district(478, [33, 39, 68, 74, 88, 94, 122, 128, 156, 162, 182, 237, 243, 257, 263, 283, 331, 337, 370, 376, 409, 415, 429, 437, 452],
             [10, 140, 205, 400], [(428, 'L'), (439, 'L'), (440, '.')]),
    district(520, [30, 36, 63, 69, 87, 93, 120, 126, 156, 162, 189, 195, 209, 215, 238, 244, 285, 291, 305, 311, 343, 349, 378, 408, 414, 446, 452, 466, 473, 490, 496],
             [10, 140, 270, 335, 400], [(465, 'L'), (475, 'L'), (476, '.')]),
    "JRRRRRJRRRRRRRRR..RRJRL..RJRLLL....R.LL..R.....LL..R.LL..RL..R......RJR.R..R..........RR....RR....RR..........LLL.L",
]
buttons = {"R": right, "J": jump, "I": BUTTON_I, "L": game.BUTTON_LEFT, ".": -1}


def skip_draw(vm):
    pass


assert game.start(vm)
assert game._screen["kind"] == "menu"
step(enter)
draw = game._draw
chips = 0
for index, route in enumerate(routes):
    assert game._screen["kind"] == "splash"
    step()
    step(BUTTON_I)
    step()
    assert game._screen["kind"] == "level"
    assert game._counters.get("Chips", 0) == chips
    assert game._flow_status == "Saved"
    assert len(game.GAME["art"]) == 261
    assert game._backdrops[26].get("strips"), index
    m = game._motion
    if index == 0:
        assert m["backgroundSpeed"] == 42 and m["rain"] == 22
        # The LCD needs one output scanline per call. Limit it to four tiles.
        bank = game._backdrops[26]
        assert len(bank["strips"][1]) == 32 * 8 * 2
        assert not vm.draw.scale_set

        def interrupted(*args):
            assert vm.draw.scale_set
            raise OSError

        try:
            game._scaled_columns(vm.draw, interrupted, bank, [], [bytes(12)],
                                 26, (0, 0, 312, 26), 0)
        except OSError:
            assert not vm.draw.scale_set
        else:
            raise AssertionError("Expected an interrupted display transfer")

        def fragmented(*args):
            raise MemoryError

        fallback = {"strips": bank["strips"]}
        assert not game._scaled_columns(vm.draw, fragmented, fallback, [], [bytes(12)],
                                        26, (0, 0, 312, 26), 0)
        assert fallback["strips"] is False and not vm.draw.scale_set
        first = hashlib.sha256(vm.draw._buffer).digest()
    # Render the first frame of every scene and selected scrolling, pickup
    # and combat frames. All input, movement, timers and collision ticks run.
    for i, key in enumerate(route):
        game._draw = draw if i in (0, 45, 80, len(route)-1) else skip_draw
        step(buttons[key])
        if index == 0 and i == 45:
            assert game._counters["Boots"] and game._player[1] < 9
            assert hashlib.sha256(vm.draw._buffer).digest() != first
        if index == 0 and i == 86:
            assert game._counters["Air"] == 2 and m["v1"] < 0
        if index == 1 and i == 80:
            assert m["flight"][9] > 0
    game._draw = draw
    assert game._mode == "won" and not game._failed, (index, game._player)
    if index % 3 == 2:
        assert game._counters["Core"] == 0
    else:
        chips += 1
        assert game._counters["Chips"] == chips
    print(game._ending, game._hp, chips)
    step()
    step(enter)
assert game._screen["title"] == "PIRATE RADIO"
step()
step(enter)
assert game._screen["kind"] == "over"
game.stop(vm)

# Resume the last encounter from disk, including all six district chips.
assert game.start(vm)
step(game.BUTTON_DOWN)
step()
step(enter)
assert game._flow_status == "Resumed"
assert game._counters["Chips"] == 6 and game._counters["Core"] == 8
game.stop(vm)

# Start fresh, clear the first checkpoint and run into the second pit.
assert game.start(vm)
step(enter)
step()
step(BUTTON_I)
step()
game._draw = skip_draw
for i in range(100):
    step(jump if i == 41 else right)
    if game._mode == "won":
        break
assert game._failed and game._motion["post"] == (22, 9)
game._draw = draw
step()
step(enter)
assert game._player == (22, 9) and game._mode == "walking"
assert game._counters["Boots"] and not game._counters.get("Chips")
game.stop(vm)

# Run to Floodline's first striped wall. Pressing J a second time alongside
# the wall must push the runner away as well as upward.
assert game.start(vm)
game._visit(vm, "n17")
game._draw = skip_draw
for i in range(130):
    step(jump if i in (36, 42, 77, 83) else right)
    if game._player == (37, 9) and game._motion["ground"]:
        break
assert game._counters["Wall"] == 1
step(jump)
step(right)
step(jump)
assert game._motion["v0"] < 0 and game._motion["v1"] < -12
game._draw = draw
game.stop(vm)
