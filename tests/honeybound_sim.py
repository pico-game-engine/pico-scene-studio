"""Run from an extracted Honeybound package, passing Picoware root, app module and optionally a Clover Hollow jump route."""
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


def terrain_trial():
    # Test the disposable copy where the first pit moved two columns left.
    step()
    step(enter)
    step()
    assert game._player == (1, 8)
    assert [a["behavior"] for a in game.GAME["actors"]] == ["ground", "horizontal"]
    assert game._blocked_cell(14, 9) and game._blocked_cell(15, 9)
    assert not game._blocked_cell(12, 9) and not game._blocked_cell(13, 9)
    walk, fly = [], []
    for _ in range(40):
        step(jump if game._player[0] == 4 and game._motion["ground"] else right)
        x, y = game._player
        walker, flyer = game._actors
        if not walk or walk[-1] != walker[0]:
            walk.append(walker[0])
        if not fly or fly[-1] != flyer[0]:
            fly.append(flyer[0])
        assert 8 <= walker[0] <= 11 and walker[1] == 8
        if y == 9:
            assert x in (12, 13) and game._failed and game._mode == "won"
            break
    print("Walker", walk, "flyer", fly, "fall", game._player, game._failed)
    assert walk[:5] == [11, 10, 9, 8, 9] and 11 in walk[5:]
    assert 12 in fly and 13 in fly and 14 in fly and y == 9
    step()
    step(enter)
    step()
    assert game._mode == "walking" and game._player == (1, 8) and not game._failed
    assert game._actors[0][:2] == [11, 8] and game._actors[1][:2] == [10, 7]
    assert not game._blocked_cell(12, 9) and game._blocked_cell(14, 9)
    print("Terrain retry passed")


def jump_route(path):
    """Check a saved Play Inspector jump route against exported Clover Hollow."""
    import json
    global clock
    with open(path) as stream:
        route = json.load(stream)
    assert route["format"] == "studio-tile-route-1" and route["scene"] == "main.picoscene"
    assert route["stepMs"] == 20 and 0 < len(route["frames"]) <= 1500
    game._visit(vm, "n1")
    assert game.GAME["title"] == "Clover Hollow"
    buttons = {"Enter": enter, "J": jump, "Right": right, "Left": game.BUTTON_LEFT}
    for i, frame in enumerate(route["frames"]):
        events = frame["input"]
        assert len(events) <= 1, ("Use at most one key edge per tick", i)
        event = (0, -1, -1)
        if events:
            key = buttons[events[0]["key"]]
            event = (1, key, key) if events[0]["down"] else (3, key, -1)
        clock = game.ticks_add(clock, route["stepMs"])
        game.run(vm, event)
        current = game._motion
        actual = {
            "grounded": current["ground"],
            "hp": game._hp,
            "score": game._score,
            "camera": game._camera[:2],
            "position": [game._player[0]+current["r0"], game._player[1]+current["r1"]],
        }
        for field in actual:
            observed = actual[field]
            expected = frame["state"][field]
            if field in ("camera", "position"):
                same = all(abs(a-b) < .001 for a, b in zip(expected, observed))
            else:
                same = observed == expected
            assert same, ((i+1)*route["stepMs"], field, expected, observed)
    print("Clover Hollow route matched", len(route["frames"]), "ticks")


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
    assert flight[5] == (-3 if strike == "Sting" and mode != "flight" else -2)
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
    assert len(game._actors) == 2
    assert {a["name"] for a in game.GAME["actors"]} == {"BeeQueen", "HiveGuard"}
    assert sum(1 for p in game.GAME["pieces"] if p[3] < 0) == 9
    assert sum(1 for p in game.GAME["pieces"] if p[3] >= 0) == 6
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
    mode = sys.argv[3] if len(sys.argv) > 3 else ""
    if mode == "terrain":
        terrain_trial()
    elif mode == "flight":
        game._visit(vm, "n9")
        boss()
        print("Two-cell flight, both dodges and both hits passed")
    elif mode == "seed":
        game._visit(vm, "n1")
        game._visit(vm, "n2")
        assert game._flow_status == "Saved"
    elif mode in ("compatible", "migrated", "rejected", "invalid-item"):
        for key in (-1, game.BUTTON_DOWN, -1, enter, -1):
            step(key)
        if mode in ("compatible", "migrated"):
            assert game.GAME["title"] == "Glass Grotto" and game._flow_status == "Resumed"
        else:
            assert game.GAME["title"] == "Clover Hollow" and game._flow_status == "No compatible checkpoint"
            game._visit(vm, "n2")
        print(mode, game._flow_status)
    elif len(sys.argv) > 3:
        jump_route(sys.argv[3])
    else:
        trail()
finally:
    game.stop(vm)
