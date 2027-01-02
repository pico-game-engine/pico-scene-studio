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
from picoware.system.buttons import BUTTON_I, BUTTON_J
from picoware.system.audio import AudioNote
gc.collect()


class Speaker:
    volume = 60

    notes = None

    def play_note(self, note):
        if self.notes is not None and note.left_frequency:
            self.notes.append(note.left_frequency)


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


def step(key=-1, ms=75, axis=False):
    global clock, last
    clock = game.ticks_add(clock, ms)
    # Right stays down during the jump. Releasing J restores the held key.
    event = (1, key, key) if key >= 0 else (3, last, -1)
    if last == jump and key == right:
        event = (3, jump, -1)
    if axis and event[1] in (right, game.BUTTON_LEFT):
        event = (event[0], right, event[2])
    last = key
    game.run(vm, event)


def logo():
    assert game._screen["kind"] == "splash" and game._screen["title"] == "HONEY TAX EVASION"
    first = hashlib.sha256(vm.draw._buffer).digest()
    step(-1, 620)
    assert first != hashlib.sha256(vm.draw._buffer).digest()
    step(-1, 1180)
    assert game._screen["kind"] == "menu"


def story():
    assert game._screen["kind"] == "splash" and game._choice == 0
    assert game._screen["story"] and game._screen["second"] > game._screen["image"]
    step()
    step(enter)
    assert game._choice == 1
    step(enter)
    assert game._choice == 1
    step(jump)
    assert game._choice == 2
    step(jump)
    assert game._choice == 2
    step(BUTTON_I)
    assert game._screen["kind"] == "level"


def parallax():
    game._visit(vm, "n1")
    assert game._motion["backgroundSpeed"] == 42 and game._motion["rain"] == 22
    assert game.GAME["layer0"][1][1] == 255 and not vm.draw.scale_set
    cell = next(iter(game._backdrops))
    bank = game._backdrops[cell]
    assert len(bank["strips"][1]) <= 32 * 8 * 2
    first = hashlib.sha256(vm.draw._buffer).digest()
    for _ in range(12):
        step(right)
    assert game._player[0] > 1 and not vm.draw.scale_set
    assert first != hashlib.sha256(vm.draw._buffer).digest()

    def fragmented(*args):
        assert vm.draw.scale_set
        raise MemoryError

    # A failed native scanline allocation must release scaling and let the
    # caller repaint this same frame with the ordinary column renderer.
    width = len(bank["strips"][1]) // (8 * 8 * 2)
    assert not game._scaled_columns(vm.draw, fragmented, bank, [], [bytes(width)],
                                    cell, (0, 0, width*cell, cell), 0)
    assert bank["strips"] is False and not vm.draw.scale_set
    step(right)


def terrain_trial():
    # Test the disposable copy where the first pit moved two columns left.
    logo()
    step(enter)
    story()
    step()
    assert game._player == (1, 8)
    assert [a["behavior"] for a in game.GAME["actors"][:2]] == ["ground", "horizontal"]
    assert game._blocked_cell(14, 9) and game._blocked_cell(15, 9)
    assert not game._blocked_cell(12, 9) and not game._blocked_cell(13, 9)
    walk, fly = [], []
    for _ in range(48):
        step(jump if game._player[0] == 4 and game._motion["ground"] else right)
        x, y = game._player
        walker, flyer = game._actors[:2]
        if not walk or walk[-1] != walker[0]:
            walk.append(walker[0])
        if not fly or fly[-1] != flyer[0]:
            fly.append(flyer[0])
        assert 8 <= walker[0] <= 11 and walker[1] == 8
        if y == 9:
            assert x in (12, 13) and game._failed and game._mode == "won"
            break
    print("Walker", walk, "flyer", fly, "fall", game._player, game._failed)
    assert walk[:6] == [10, 9, 8, 9, 10, 11] and 10 in walk[6:]
    assert 12 in fly and 13 in fly and 14 in fly and y == 9
    step()
    step(enter)
    step()
    assert game._mode == "walking" and game._player == (1, 8) and not game._failed
    assert game._actors[0][:2] == [10, 8] and game._actors[1][:2] == [11, 7]
    assert 10 < 10+game._glides[0][0] < 11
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
        assert game._flight_cells(game._motion["flight"])[4:] == (-3, 0)
    assert "Alarm" not in game._hud and "Wave0" in game._hud
    direction = "up" if strike == "Sting" else "right"
    for i in range(3):
        assert game._hud["Wave"+str(i)].split("|")[1:3] == ["wind", direction]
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
    assert sum(1 for p in game.GAME["pieces"] if p[3] >= 0) == 4
    assert game._counters["QueenHP"] == 8 and "music" in game._tracks
    attack("Buzz", "Sting", False, 18)
    attack("Wings", "Gust", False, 0)
    attack("Buzz", "Sting", True, 0)
    attack("Wings", "Gust", True, 18)
    # Enter the wing from the side, then jump up through it. Neither hits.
    game._visit(vm, "n9")
    for key in [right]*6 + [-1]*3 + [enter] + [-1]*8:
        step(key)
    assert game._hp < 100 and game._counters["QueenHP"] == 8
    game._visit(vm, "n9")
    attack("Buzz", "Sting", True, 0)
    advance_to("Return")
    assert game._counters["Open"] and "LEFT" in game._hud["Wing"]
    hits = []
    left = game.BUTTON_LEFT
    volley = [enter]+[-1]*3+[right]*12+[left]*11+[right]*9
    # Model both directions as one horizontal axis, so changing direction
    # releases the old one even when there is no neutral tick.
    for index,key in enumerate(volley+[left]*16+[right]*2+[-1]*16+volley+[left]*2):
        before = game._player[0] - game._flight_cells(game._motion["flight"])[4]
        step(key, 105 if index in (52,53) else 75, axis=True)
        if game._mode == "walking":
            compare()
        hp = game._counters["QueenHP"]
        if hp != 8-len(hits):
            hits.append(hp)
            dx = game._flight_cells(game._motion["flight"])[4]
            assert (3 if hp % 2 else 6) in (before, game._player[0]-dx)
        if game._mode == "won":
            break
    assert hits == list(range(7, -1, -1)) and game._mode == "won" and not game._failed
    print(game._ending, hits)
    step()
    step(enter)
    assert game._screen["title"].startswith("VICTORY") and game._choice == 0
    for page in range(1,6):
        step()
        step(enter)
        assert game._choice == page
    assert "hoping" in game._screen["story"].split("\n\n")[5]
    step(-1, 2999)
    assert game._choice == 5
    step(-1, 1)
    assert game._screen["kind"] == "over"


def trail():
    logo()
    # Settings have a separate file. Cancel is the default delete choice.
    for key in (game.BUTTON_DOWN, -1, game.BUTTON_DOWN, -1, enter, -1):
        step(key)
    assert game._screen["title"]=="Settings"
    for key in (game.BUTTON_DOWN, -1, enter, -1):
        step(key)
    game._options = None
    assert game._setting("music")==0
    for key in (enter, -1, game.BUTTON_UP, -1, game.BUTTON_UP, -1, enter, -1):
        step(key)
    assert game._setting("music")==1 and game._screen["choices"][game._choice]=="Cancel"
    for key in (enter, -1, game.BUTTON_UP, -1, enter, -1):
        step(key)
    step(enter)
    story()
    step()
    assert game._project_keys[43]=="Pause"
    step(43)
    paused = game.ticks_ms(), game._player[:], dict(game._timers)
    step(43)
    step(-1,5000)
    step(jump)
    step()
    assert paused == (game.ticks_ms(), game._player, game._timers)
    step(43)
    assert game._pause_at is None and game.ticks_ms()==paused[0]
    step()
    assert game._project_keys[enter] == game._project_keys[jump] == "Jump"
    step(game.BUTTON_UP)
    assert game._motion["ground"]
    step()
    for width, expected in ((90, 10), (102, 13), (114, 15), (129, 16), (144, 20)):
        gc.collect()
        assert game._mode == "walking" and "music" in game._tracks
        # Jump at the start of each gap or raised platform, including the new far end.
        assert len(game.GAME["rows"][0]) == width
        targets = [x for x in range(1, width) if game._blocked_cell(x-1, 9)
                   and not game._blocked_cell(x-1, 8)
                   and (game._blocked_cell(x, 8) or not game._blocked_cell(x, 9))]
        # Time the first patrol so a stomp rebound clears the next gap.
        for _ in range({"Lantern Marsh":38, "Frostspire":37}.get(game.GAME["title"],0)):
            step()
        jumps = 0
        channels = set()
        fractional = False
        for i in range(3*width):
            key = right
            if game._motion["ground"] and any(0 < x-game._player[0] <= 2 for x in targets):
                key = jump
                jumps += 1
            step(key)
            for actor,spec in zip(game._actors,game.GAME["actors"]):
                assert spec["behavior"] == "route" or actor[0] == -1 or game._blocked_cell(actor[0], 9), actor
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
        assert game._player[0] == width-2
        assert fractional and jumps == expected and channels == {"music", "sound"}, (fractional, jumps, channels)
        print(game._ending, jumps, "jumps")
        step()
        step(enter)
        story()
        step()

    boss()
    assert game._screen["kind"] == "over"
    for key in (enter, -1, game.BUTTON_DOWN, -1, enter, -1):
        step(key)
    assert game.GAME["title"] == "Royal Apiary" and game._flow_status == "Resumed"
    assert game._counters["QueenHP"] == 8
    game._visit(vm, "n1")
    for _ in range(48):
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


def posts():
    for level in range(1,6):
        game._visit(vm,"n"+str(level))
        assert game._motion["travelPercent"]==70 and "post" not in game._motion
        assert len(game._motion["posts"])==2
        for x,y in game._motion["posts"]:
            assert not game._blocked_cell(x,y) and game._supported(x,y)
            game._player=(x-1,y-2)
            game._move_cell(vm,x,y-2)
            assert game._motion["post"]==(x,y)
            game._draw(vm)
            compare()
            game._mode,game._failed="won",True
            step()
            step(enter)
            assert game._player==(x,y) and game._hp==100 and game._motion["ground"]
            assert game._motion["post"]==(x,y)
            step()
        first=game._motion["posts"][0]
        game._player=(first[0]-1,first[1])
        game._move_cell(vm,*first)
        assert game._motion["post"]==(x,y)
        print("Retry positions verified",level,game._motion["posts"])
    game._visit(vm,"n9")
    assert "post" not in game._motion and "posts" not in game._motion
    game._visit(vm,"n1")
    step()
    step(right,100)
    # The original 100 ms hold travels 0.5725 cells after friction.
    assert abs(game._player[0]+game._motion["r0"]-1-.5725*.7)<.001
    assert game._glides[0][2] in range(450,601)
    print("Ground speed, patrol and level reset verified")


def controls():
    # Land on the floor, then the raised block at column 6. Releasing
    # direction in flight must retain momentum until the landing.
    for run_ticks, landing in ((1, 8), (3, 7)):
        game._visit(vm, "n1")
        assert not game._glides
        for _ in range(run_ticks):
            step(right)
        assert game._player_frame(clock) in (1, 4)
        step(enter)
        for _ in range(run_ticks):
            step(right)
        assert game._player_frame(clock) == 5
        moving = False
        for i in range(60):
            step(-1, 20)
            if i == 0:
                assert game._motion["v0"] > 4
            if any(0 < abs(g[0]) < 1 for g in game._glides.values()):
                moving = True
                compare()
            if game._motion["ground"]:
                break
        m = game._motion
        assert m["ground"] and game._player[1] == landing and moving
        x = game._player[0]+m["r0"]
        for _ in range(5):
            step(-1, 20)
        assert m["v0"] == 0 and abs(game._player[0]+m["r0"]-x) < .24
        step(-1, 250)
        assert game._glides and game._player_frame(clock) == 0
        step(game.BUTTON_LEFT)
        assert game._player_frame(clock) in (7, 8)
        step(enter)
        assert game._player_frame(clock) == 9
    print("Landing, directional sprites and patrol interpolation passed")


def combat():
    from picoware.system.buttons import BUTTON_I, BUTTON_P
    game._visit(vm, "n1")
    assert game._project_keys[BUTTON_I] == game._project_keys[BUTTON_P] == "Roar"
    def enemy():
        return game._actors[0][0]+game._glides[0][0]
    step(-1, 50)
    x = enemy()
    step(-1, 50)
    assert 0 < enemy()-x < .2 and game._player == (1, 8)
    step(BUTTON_I, 50)
    assert game._counters["Charging"] == 1 and not game._glides[0][3]
    growl = game._tracks["sound"]
    assert growl[0] == 52 and growl[1] == [146,104,121,86,105,73,91,62]
    assert game._motion["pulseMs"] == 780 and "pulseMs" not in game._capture()[3]
    step(-1, 50)
    step(BUTTON_P, 50)
    assert game.ticks_diff(game._timers["Ready"][0], clock) == 5900
    assert game._tracks["sound"] is growl and game._motion["pulseMs"] == 680
    # Isolate the wave pixels from the HUD and moving enemies in the same frame.
    def frame(ms):
        game._motion["pulseMs"] = ms
        game._tile_view = None
        game._draw(vm)
        return hashlib.sha256(vm.draw._buffer).digest()
    plain, later, now = frame(0), frame(430), frame(680)
    assert now != later and plain != now and plain != later
    compare()
    for _ in range(7):
        step(-1, 100)
    assert not game._motion["pulseMs"] and "sound" not in game._tracks
    advance_to("Ready")
    assert game._counters["Charging"] == 0
    # Approach the current patrol, then freeze it mid-step with P.
    game._player = (round(enemy()), 8)
    step(BUTTON_P, 50)
    assert game._motion["pulseMs"] == 780 and game._tracks["sound"][1] == growl[1]
    frozen = enemy()
    assert game._glides[0][3] == 1950 and not game._glides[1][3]
    for _ in range(19):
        step(-1, 100)
        assert game._hp == 100 and enemy() == frozen
    step(-1, 50)
    assert not game._glides[0][3] and game._hp == 89
    step(-1, 50)
    assert game._hp == 89 and enemy() != frozen
    game._visit(vm, "n1")
    game._player = (11, 8)
    step(BUTTON_I, 50)
    assert game._glides[0][3] == 1950 and game._hp == 100
    step(enter, 75)
    for _ in range(25):
        step(-1, 50)
        if game._counters.get("Stomps"):
            break
    assert game._motion["v1"] < 0 and game._hp == 100
    assert game._actors[0][:2] == [-1, -1] and game._counters["Stomps"] == 1
    compare()
    snap = game._capture()
    game._restore(snap, vm)
    step(-1, 50)
    assert game._actors[0][0] == -1
    game._visit(vm, "n1")
    assert game._actors[0][0] == 11 and not game._glides
    # Defeating the hive guard must never count as a wing hit.
    game._visit(vm, "n9")
    guard = next(i for i,spec in enumerate(game.GAME["actors"]) if spec["name"] == "HiveGuard")
    game._player = (3, 7)
    game._motion["ground"] = False
    game._motion["v1"] = 6
    step(-1, 50)
    assert game._actors[guard][0] == -1 and game._counters["Stomps"] == 1
    assert game._counters["QueenHP"] == 8
    print("I/P stun, recharge, continuous movement, bounce, checkpoint and retry passed")


def pollen():
    from picoware.system.buttons import BUTTON_I

    def live():
        return [s for s in game._motion["shots"] if s[4]]

    def aim():
        game._visit(vm, "n2")
        vm.audio.notes = []
        step(-1, 50)
        bee = next(i for i, a in enumerate(game.GAME["actors"]) if a["name"] == "PollenBee1")
        where = game._muzzle(bee)
        for _ in range(12):
            step(-1, 50)
        assert not live() and game._muzzle(bee) == where
        assert vm.audio.notes[:8] == [169,222,174,231,184,246,193,268]
        step(-1, 50)
        assert len(live()) == 1
        for _ in range(2):
            step(-1, 50)
        assert [1370,692,298] == vm.audio.notes[-3:]
        vm.audio.notes = None
        return bee

    aim()
    for _ in range(20):
        step(-1, 50)
    assert game._hp == 90 and not live()
    aim()
    direction = live()[0][2:4]
    for _ in range(6):
        step(-1, 50)
    step(jump, 50)
    assert live()[0][2:4] == direction
    for _ in range(20):
        step(-1, 50)
    assert game._hp == 100
    bee = aim()
    game._player = (3, 8)
    step(BUTTON_I, 50)
    assert not live() and game._glides[bee][3] == 1950
    assert "shots" not in game._capture()[3]
    game._player = (5, 5)
    game._motion["ground"] = False
    game._motion["v1"] = 6
    step(-1, 50)
    assert game._actors[bee][0] == -1 and game._motion["popMs"] and game._motion["v1"]<0
    # A terrain hit consumes the shot before it can cross a wall.
    game._motion["shots"][0][:] = [1,8,0,12,2000,10,0]
    game._projectiles(vm,game._motion,150,5,5)
    assert not live() and game._hp == 100

    # Burst shots are staggered. A spread uses three distinct directions on
    # one tick. Moving outside the view must cancel an unfinished wind-up.
    for pattern in ("burst", "spread"):
        game._visit(vm, "n2")
        game._arm(game._motion,"PollenBee1,"+pattern+",5,10,0,650,0")
        for _ in range(14):
            step(-1, 50)
        if pattern == "burst":
            assert len(live()) == 1
            for count in (2,3):
                for _ in range(4):
                    step(-1, 50)
                assert len(live()) == count
        else:
            assert len(set((s[2],s[3]) for s in live())) == 3
        assert bee not in game._motion["guns"]
    game._visit(vm, "n2")
    step(-1, 50)
    assert game._motion["guns"][bee][8]
    game._camera = (10,0,clock)
    game._projectiles(vm,game._motion,50,1,8)
    assert not game._motion["guns"][bee][8] and not live()

    for level, tones in (("n2",[435,548,464,369,285,207,146,101]),
                         ("n9",[119,920,182,740,155,470,140,302,119,89])):
        game._visit(vm, level)
        vm.audio.notes = []
        if level == "n2":
            game._take_hit(vm,100)
        else:
            game._counters["QueenHP"] = 0
            game._trigger(vm,"signal:CheckQueen")
        game._draw(vm)
        frames = set()
        for _ in range(20):
            step(-1, 50)
            frames.add(hashlib.sha256(vm.draw._buffer).digest())
        assert len(frames) >= 8 and game._motion["finished"]
        assert vm.audio.notes == tones
        vm.audio.notes = None
    print("Pollen timing, hit, dodge, roar, stomp, terrain, animated endings and four pitch curves passed")


assert game.start(vm)
try:
    mode = sys.argv[3] if len(sys.argv) > 3 else ""
    if mode == "parallax":
        parallax()
    elif mode == "posts":
        posts()
    elif mode == "pollen":
        pollen()
    elif mode == "terrain":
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
        logo()
        for key in (-1, game.BUTTON_DOWN, -1, enter, -1):
            step(key)
        if mode in ("compatible", "migrated"):
            assert game.GAME["title"] == "Glass Grotto" and game._flow_status == "Resumed"
        else:
            story()
            assert game.GAME["title"] == "Clover Hollow" and game._flow_status == "No compatible checkpoint"
            game._visit(vm, "n2")
        print(mode, game._flow_status)
    elif len(sys.argv) > 3:
        jump_route(sys.argv[3])
    else:
        trail()
        posts()
        controls()
        combat()
        pollen()
finally:
    game.stop(vm)
