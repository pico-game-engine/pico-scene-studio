"""Run an exported Game_Foundry package with the Picoware MicroPython simulator."""
import sys
root = sys.argv[1]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw
import Game_Foundry as game


class Speaker:
    notes = 0
    attacks = []

    def play_note(self, note):
        if note.left_frequency:
            self.notes += 1
            self.attacks.append((now, note.left_frequency))


class VM:
    draw = Draw()
    button = -1
    audio = Speaker()


vm = VM()
now = 20000
game.ticks_ms = lambda: now


def press(button):
    game.run(vm, (1, button, button))
    game.run(vm, (3, button, button))


# No checkpoint yet. Continue falls back to Ignition.
assert game.start(vm)
press(game.BUTTON_DOWN)
press(game.BUTTON_CENTER)
assert game.GAME["beatmap"]["machine"] == 0
game.stop(vm)
game._write_save(game._flow_path(), ["obsolete", "n5", "", [], {}, [], {}, {}, ""])
assert game.start(vm)
press(game.BUTTON_DOWN)
press(game.BUTTON_CENTER)
assert game.GAME["beatmap"]["machine"] == 0 and game._flow_status != "Resumed"
assert game._mode == "walking"
assert game._read_save(game._flow_path())[0] == "obsolete"
# Only a deliberate Start shift should replace the rejected checkpoint.
game.stop(vm)
assert game.start(vm)
press(game.BUTTON_CENTER)
assert game._flow_status == "Saved"
now += 60000
game.run(vm, (0, 0, 0))
now += 550
game.run(vm, (0, 0, 0))
assert game._failed and game._mode == "won"
press(game.BUTTON_CENTER)
for stage in range(5):
    if stage == 1:
        game.stop(vm)
        assert game.start(vm)
        press(game.BUTTON_DOWN)
        press(game.BUTTON_CENTER)
        assert game._flow_status == "Resumed", game._flow_status
    chart = game.GAME["beatmap"]
    assert chart["machine"] == stage
    start = game._beat["start"]
    vm.audio.attacks.clear()
    expected = []
    pitches = (262, 294, 330, 349, 392, 440, 494)
    for t, lane, length in chart["notes"]:
        at = start + game._beat_time(t)
        if expected and expected[-1][0] == at:
            expected[-1] = (at, max(expected[-1][1], pitches[lane]))
        else:
            expected.append((at, pitches[lane]))
    for t, lane, length in chart["notes"]:
        now = start + game._beat_time(t)
        key = game._lanes[lane]
        game.run(vm, (1, key, key))
        assert game._tone[1] == start + game._beat_time(t + max(1,length))
        if length:
            # Empty FIFO polls between the edges must preserve the physical hold.
            for tick in range(t, t+length):
                now = start + game._beat_time(tick) + 35
                game.run(vm, (0, 0, 0))
                assert game._beat["held"] & (1 << lane), (stage, t, tick)
        now = start + game._beat_time(t + length)
        game.run(vm, (3, key, key))
    now += 550
    game.run(vm, (0, 0, 0))
    print(game.GAME["title"], game._beat["perfect"], game._score)
    assert vm.audio.attacks == expected
    assert game._beat["perfect"] == len(chart["notes"])
    assert game._mode == "won" and not game._failed
    assert game._beat["shifted"] == (stage == 4)
    assert game._counters["Bolts"] >= len(chart["notes"])*2
    press(game.BUTTON_CENTER)
assert game._screen["kind"] == "over" and vm.audio.notes
game.stop(vm)
assert game.start(vm)
press(game.BUTTON_CENTER)
assert game.GAME["beatmap"]["machine"] == 0
game.stop(vm)
print("Foundry campaign passed", vm.audio.notes)
