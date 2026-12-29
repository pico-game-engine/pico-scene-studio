"""Exercise the King timeline with Picoware MicroPython in an extracted package."""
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


class CueSink:
    count = 0

    def play_note(self, note):
        self.count += 1


vm.audio = CueSink()
try:
    step(game.OK, 8)
    motion = step(game.TICK, 9)
    assert motion['spell'] == 9 and motion['shot']['event'] == 'swap'
    assert motion['shot']['stars'] and motion['shot']['sound'] == 'chime'
    game.adv_sound(vm)
    game.adv_sound(vm)
    assert vm.audio.count == 1
    step(game.TICK, 8)
    assert g.view()[0] == 9 and not g.shot
    step(game.CANCEL)
    step(game.LEFT, 15)
    assert g.target()['name'] == "Candles"
    step(game.OK)
    step(game.DOWN)
    step(game.OK, 3)
    assert g.items() == ['Wax'] and g.shot['id'] == 'pocket'
    shot = step(game.TICK, 5)['shot']
    assert shot['stars'] and shot['flash'] and shot['dx'] and shot['event'] == 'marker'
    game.adv_sound(vm)
    step(game.CANCEL)
    assert g.history[-1][3] == 'Mine. Provisionally.'
    assert not g.shot and not g.menu and g.items() == ['Wax']
    step(game.RIGHT, 38)
    assert g.target()['name'] == 'Golden griffin'
    step(game.OK)
    step(game.DOWN)
    step(game.OK, 3)
    assert g.shot['id'] == 'pocket'
    step(game.TICK, 5)
    game.adv_sound(vm)
    step(game.TICK, 11)
    assert not g.shot and vm.audio.count == 3
    assert g.items() == ['Wax','Queue_ticket']
    step(game.BAG)
    assert g.menu[1] == "Queue ticket"
    print(name, "passed swap, skip and reuse", g.items(), vm.audio.count, "sound requests")
finally:
    game.stop(vm)
