"""MicroPython payload after creator_inputs.controls() has stopped King."""
import gc


def input_cycles():
    # The desktop timing fixture has a draw-only VM. On PicoCalc, also
    # acquire and release the real keyboard while injecting decoded events.
    keyboard = hasattr(vm, "input_manager")
    print("Native keyboard ownership", keyboard)
    # Keep one module loaded, as on restart from the game menu. Stop while
    # moving, without sending a release that could mask stale input state.
    for cycle in range(1, 31):
        assert game.start(vm)
        try:
            assert not game._held_codes and not game._down
            assert game._read_fifo is None and game._polling is None
            if keyboard:
                assert game._open_keyboard(vm)
                # Poll the board once without assuming that any key was pressed.
                game._keyboard_event(vm)
            for i in range(8):
                game.adv_game.key(game.OK)
            for i in range(17):
                game.adv_game.key(game.TICK)
            tap(game.CANCEL)
            x = game.adv_game.x
            game.run(vm, (1, game.RIGHT, game.RIGHT))
            assert game.adv_game.x == x + 5
            assert game._down and game._held_codes
            if cycle == 1 or cycle % 5 == 0:
                gc.collect()
                print("Active with held key", cycle, "free", gc.mem_free())
        finally:
            game.stop(vm)
        assert not game._held_codes and not game._down
        assert game._read_fifo is None and game._polling is None and not game._ctrl_down
        assert game.adv_file is None and game.adv_game is None
        assert game.adv_buffer is None and game.adv_layers is None and game.adv_base is None
        gc.collect()
        if cycle == 1 or cycle % 5 == 0:
            print("Stopped with held key", cycle, "free", gc.mem_free())


input_cycles()
