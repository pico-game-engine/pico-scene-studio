"""Run with Picoware simulator MicroPython from extracted moon.zip or motion.zip.

Pass the Picoware checkout and the package's module name. The motion fixture
is authored by check_king.check_motion. Candlelight is the stock example.
"""
import sys

root, name = sys.argv[1:3]
sys.path.insert(0, root+"/src/MicroPython")
sys.path.insert(0, root+"/simulator/hardware")
sys.path.insert(0, "picoware/apps/games")
import sim_runtime
sim_runtime.configure(root, ".", "", 1, "picocalc-pico2w", 0, True, False, False, False, "",
                      _network_mode="offline", _audio_mode="silent")
from picoware.gui.draw import Draw


class VM:
    draw = Draw()
    button = -1
    audio = None


vm = VM()
game = __import__(name)
assert game.start(vm)
g = game.adv_game


def step(key, count=1):
    for i in range(count):
        g.key(key)
        game.adv_paint(vm.draw)
    return g.motion()


try:
    if g.title:
        step(game.OK)
        step(game.CANCEL)
        # The full game places Pip at the throne. Room preview starts at 42.
        while g.x > 45:
            step(game.LEFT)
    step(game.OK)
    step(game.DOWN)
    assert step(game.OK)["states"][0] == "walk"
    step(game.TICK)
    step(game.OK)
    assert not g.items() and not g.pages
    if g.blank:
        assert step(game.TICK, 21)["poses"][0] == 14 and g.x == 145
        assert step(game.OK)["poses"][0] == 30
        step(game.TICK, 6)
        assert step(game.OK)["poses"][0] == 10
        assert step(game.TICK, 7)["poses"][8] == 5
        assert step(game.TICK, 14)["poses"][8] == -1
        step(game.OK)
        step(game.DOWN)
        assert step(game.OK)["states"][8] == "entrance"
        assert step(game.TICK, 14)["states"][8] == "talk"
    else:
        step(game.TICK, 4)
        assert g.x == 24 and not g.items()
        if g.motion()["states"][0] == "pickup":
            assert step(game.TICK, 7)["states"][0] == "talk" and g.items()==["Wax"]
            assert step(game.OK)["states"][0] == "shock"
            step(game.TICK, 6)
            step(game.OK)
            assert step(game.OK)["states"][14] == "exit"
            assert step(game.TICK, 6)["offsets"][14] == -72 and g.room == 0
            step(game.TICK, 5)
        else:
            assert step(game.OK)["states"][0] == "shock"
            step(game.TICK, 5)
            assert step(game.OK)["states"][0] == "pickup"
            assert step(game.TICK, 7)["states"][14] == "exit"
            assert step(game.TICK, 5)["offsets"][14] == -70 and g.room == 0
            step(game.TICK, 4)
        assert g.room == 1 and not g.motion()["loot"]
    assert g.items() == ["Wax"]
    print(name, "passed", g.room, g.view()[4], g.items())
finally:
    game.stop(vm)
