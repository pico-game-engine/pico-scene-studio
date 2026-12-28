"""Run Moon Vault from an extracted SD package in the Picoware simulator."""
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

import gc
from time import ticks_ms, ticks_diff


def tap(button):
    vm.button = button
    game.run(vm, (1, button, button))
    vm.button = -1
    game.run(vm, (3, button, button))


def check(scene, items, flags):
    assert game._screen['scene'] == 'scenes/'+scene+'.picoscene'
    if scene == 'Lumen':
        assert game.adv_game.items() == items
        assert set(game.adv_game.flags) == set(flags+items)
        assert not game._game and not game._objects
    else:
        assert game.adv_game is None and game.adv_file is None
        assert set(game._items if game.TILES else game._inventory) == set(items)
        assert game._flags == set(flags)
        if scene == 'Maze':
            assert not game._game and not game._objects
    gc.collect()
    print(scene, game._flow_status, items, flags, gc.mem_free(), 'free')


ok = game.BUTTON_CENTER


def transition(scene, items, flags, reload):
    before = ticks_ms()
    tap(ok)
    print('Transition ms', ticks_diff(ticks_ms(),before))
    check(scene, items, flags)
    assert game._flow_status == 'Saved'
    if reload:
        game.stop(vm)
        assert game.start(vm)
        tap(game.BUTTON_DOWN)
        tap(ok)
        check(scene, items, flags)
        assert game._flow_status == 'Resumed'


def solve():
    for step in 'RRRLDDLLDDRRDDLLDDRRRRRRRRRU':
        tap({'L':game.BUTTON_LEFT, 'R':game.BUTTON_RIGHT,
             'U':game.BUTTON_UP, 'D':game.BUTTON_DOWN}[step])
    assert game._mode == 'won' and game._score == 2


try:
    transition('Lumen', [], [], False)
    for _ in range(3):
        tap(ok)
    check('Lumen', ['Key'], [])
    tap(ok)
    tap(ok)
    for lap in range(3):
        transition('Dungeon', ['Key'], [], lap == 0)
        tap(ok)
        assert game._ending
        check('Dungeon', [], ['flag_open'])
        transition('Maze', [], ['flag_open'], lap == 0)
        solve()
        check('Maze', [], ['flag_open','flag_lit'])
        transition('Lumen', [], ['flag_lit'], lap == 0)
        tap(ok)
        assert game.adv_game.menu[0] == 'Report back'
        tap(ok)
        assert 'moon is back on' in game.adv_game.view()[5]
        tap(ok)
        tap(ok)
        tap(game.BUTTON_DOWN)
        tap(ok)
    print('Moon Vault passed three laps and checkpoint reloads')
finally:
    game.stop(vm)
