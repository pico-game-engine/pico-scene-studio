"""Run the Candlelight puzzle from an extracted package in the Picoware simulator."""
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



def choose(label):
    assert label in g.menu, (label, g.menu, g.view())
    step(game.DOWN, g.menu.index(label))
    return step(game.OK)


def go(x):
    step(game.RIGHT if x > g.x else game.LEFT, abs(x-g.x)//5)
    assert abs(g.x-x) < 5, (x, g.view())


def action(x, label):
    go(x)
    step(game.OK)
    return choose(label)


try:
    step(11)
    choose("Cloud")
    assert "silver linings" in g.view()[5]
    step(game.OK)
    step(game.CANCEL)
    assert action(217, "Talk")["face"] == 8
    step(game.OK)
    choose("How old are you?")
    assert g.motion()["states"][8] == "happy"
    step(game.OK)
    action(217, "Talk")
    assert "Still working" in g.view()[5]
    step(game.OK)
    assert len(g.menu) == 2
    choose("How do I make a wish?")
    step(game.OK)
    action(87, "Take wick")
    step(game.OK)
    action(87, "Take wick")
    assert "already took" in g.view()[5] and g.items() == ["Wick"]
    step(game.OK)
    go(167)
    step(game.BAG)
    choose("Wick")
    assert "needs wax" in g.view()[5] and g.items() == ["Wick"]
    step(game.OK)
    action(42, "Borrow some wax")
    step(game.TICK, 22)
    step(game.OK)
    step(game.TICK, 6)
    step(game.OK)
    step(game.TICK, 21)
    assert g.items() == ["Wick", "Wax"] and 8 in g.hidden
    action(165, "Call Lumen back")
    step(game.TICK, 14)
    step(game.OK)
    step(game.BAG)
    choose("Wax")
    choose("Combine with Wick")
    step(game.OK)
    assert g.items() == ["Taper"]
    step(game.BAG)
    choose("Taper")
    step(game.OK)
    assert g.items() == ["Lit_taper"]
    action(215, "Talk")
    step(game.OK)
    assert g.menu == ["Is this bright enough?", "Leave"]
    step(game.CANCEL)
    step(game.BAG)
    choose(g.menu[0])
    assert "another birthday" in g.view()[5]
    step(game.OK)
    assert "flag_done" in g.flags and not g.items()
    go(280)
    step(game.OK)
    assert g.room == 1
    step(game.SAVE)
    step(game.UP)
    step(game.OK)
    assert "saved" in g.view()[5], g.view()
    step(game.OK, 2)
    assert g.room == 0
    step(game.LOAD)
    step(game.UP)
    step(game.OK)
    assert g.room == 1
    step(game.OK)
    action(217, "Talk")
    assert "Best birthday" in g.view()[5]
    step(game.OK)
    step(game.CANCEL)
    choose("History")
    choose(g.menu[0])
    assert "Best birthday" in g.view()[5]
    print(name, "passed", g.flags, len(g.history))
finally:
    game.stop(vm)
