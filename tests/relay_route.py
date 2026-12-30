"""Silent decoded-key route shared by PicoCalc and the desktop simulator."""
import gc
from time import ticks_ms, ticks_diff, sleep_ms


def relay(game, vm):
    def tap(key):
        game.run(vm, (1, key, key))
        game.run(vm, (3, key, key))

    def stage(name):
        assert game._screen["scene"] == "scenes/"+name+".picoscene", game._screen["scene"]
        gc.collect()
        print(name, game._flow_status, gc.mem_free(), "free")

    def entrance():
        stage("Relay")
        assert "Key" in game._items and game._beat["hits"] == 0
        assert not game._counters.get("Accuracy")

    def poll_until(ms):
        while ticks_diff(ticks_ms(), game._beat["start"]) < ms:
            game.run(vm, (0, 0, 0))
            sleep_ms(5)

    ok = game.BUTTON_CENTER
    assert vm.audio is None
    for _ in range(7):
        tap(ok)
    entrance()
    assert game._flow_status == "Saved"
    # Miss the entire pattern. The retry must not replace the entry save
    # with the failed attempt's empty transfer.
    poll_until(2600)
    assert game._mode == "won" and game._failed
    tap(ok)
    entrance()
    game.stop(vm)
    assert game.start(vm)
    tap(game.BUTTON_DOWN)
    tap(ok)
    entrance()
    assert game._flow_status == "Resumed"
    poll_until(750)
    tap(game.BUTTON_LEFT)
    poll_until(1375)
    key = game.BUTTON_O
    game.run(vm, (1, key, key))
    poll_until(1800)
    game.run(vm, (3, key, key))
    poll_until(2500)
    assert game._mode == "won" and not game._failed and game._beat["hits"] == 2
    print("Tap and hold", game._counters["Accuracy"])
    tap(ok)
    stage("Dungeon")
    assert "Key" in game._inventory
    tap(ok)
    assert game._ending and "flag_open" in game._flags
    tap(ok)
    stage("Maze")
    assert "flag_open" in game._flags and not game._beat
    for step in "RRRLDDLLDDRRDDLLDDRRRRRRRRRU":
        tap({"L":game.BUTTON_LEFT, "R":game.BUTTON_RIGHT,
             "U":game.BUTTON_UP, "D":game.BUTTON_DOWN}[step])
    assert game._mode == "won" and game._score == 2
    game.run(vm, (1, ok, ok))
    stage("Lumen")
    # A repeat before release belongs to the previous level.
    game.run(vm, (1, ok, ok))
    assert not game.adv_game.menu and not game.adv_game.pages
    game.run(vm, (3, ok, ok))
    tap(ok)
    assert game.adv_game.menu[0] == "Report back"
    print("Relay route passed")
