# Last layer of a player with named controls, outside any Game Flow. The
# PicoCalc background reader consumes presses and discards releases. Own its
# FIFO while playing so an empty poll never means that a key was released.
_player_run, _player_stop = run, stop
_read_fifo = _polling = None
_restore_idle = None
_ctrl_down = False
_held_codes = {}
# Standalone adventures use this adapter without gameplay.py or a beat map.
_beat = None


def _open_keyboard(vm):
    global _read_fifo, _polling, _restore_idle
    import picoware_boards
    if picoware_boards.BOARD_ID not in (0, 1, 2, 3, 7, 21):
        return False
    try:
        from picoware_keyboard import set_background_poll
        from picoware_southbridge import read_keyboard
        vm.input_manager.key_to_button
    except (ImportError, AttributeError):
        return False
    set_background_poll(False)
    _polling = set_background_poll
    _read_fifo = read_keyboard
    # Direct key reads bypass ViewManager's idle timer. Picoware's native
    # manager exposes a setter only, and the launcher enables idle on exit.
    if hasattr(vm, "set_low_power_mode_allowed"):
        override = globals().get("_idle_override")
        _restore_idle = override[1] if override else getattr(vm, "low_power_mode_allowed", True)
        if not override:
            vm.set_low_power_mode_allowed(bool(_setting("lowPower")) if "_setting" in globals() else False)
    return True


def _close_keyboard(vm):
    global _read_fifo, _polling, _ctrl_down, _restore_idle
    try:
        if _polling:
            _polling(True)
    finally:
        _read_fifo = _polling = None
        _ctrl_down = False
        _held_codes.clear()
        if _restore_idle is not None:
            allowed = _restore_idle
            _restore_idle = None
            vm.set_low_power_mode_allowed(allowed)


def _keyboard_event(vm):
    global _ctrl_down
    # Discard only auto-repeat words. Stop at empty or the first edge so
    # a short tap still gets its own frame. Bound work on a noisy FIFO.
    for _ in range(8):
        word = _read_fifo()
        if word >> 8 != 2:
            break
    state, code = word >> 8, word & 255
    if code == 0xa5:
        if state in (1, 3):
            _ctrl_down = state == 1
        return None
    if state not in (1, 3):
        return None
    # Match the physical key on release even after letting go of Ctrl.
    physical = code + 32 if 65 <= code <= 90 else code
    if state == 3:
        return state, physical, -1
    if _ctrl_down:
        if 48 <= code <= 57:
            code += 0xe0 - 48
        elif code in (0xb5, 0xb6):
            code += 0xc2 - 0xb5
    return state, physical, vm.input_manager.key_to_button(code)


def _key_frame(vm, event):
    # Rule inputs and rhythm lanes own holds. Leave menu, interaction and
    # grid presses one-shot, including Enter on the way into a level.
    if not _down and not (_beat and _beat["held"] and _mode=="walking"):
        _held_codes.clear()
    button = -1
    if event:
        state, physical, button = event
        if state == 3:
            _held_codes.pop(physical, None)
            button = -1
        elif button == 80:  # Home and F1 normally belong to ViewManager.run.
            _close_keyboard(vm)
            while vm._stack_depth:
                last = vm._stack_depth == 1
                vm.back(should_clear=last, should_start=last)
            return
        elif button == 87:
            vm.draw.screenshot("screenshot%s.bmp" % vm.time.date)
            button = -1
        elif button == BUTTON_BACK:
            _close_keyboard(vm)
            return _player_run(vm, button)
        elif button >= 0:
            _held_codes[physical] = button
    if button < 0:
        for held in _held_codes.values():
            button = held
    return _player_run(vm, button)


def run(vm, event=None):
    global _read_fifo
    try:
        if event is not None:  # Test Installed Game supplies decoded edges.
            return _key_frame(vm, event if event[0] else None)
        if _read_fifo is None:
            if not _open_keyboard(vm):
                _read_fifo = False
            if vm.button != -1:
                return _player_run(vm)
        if not _read_fifo:
            return _player_run(vm)
        return _key_frame(vm, _keyboard_event(vm))
    except:
        # Picoware logs the traceback after unwinding the view. Preserve the
        # tile and input state before releasing the keyboard clears it.
        try:
            if _read_fifo and globals().get("_motion") and hasattr(vm, "log"):
                from gc import mem_free
                vm.log("[Player] %s tile=%s action=%s mode=%s free=%d lowPower=%s" %
                       (GAME.get("title",""), _player, _down, _mode, mem_free(),
                        getattr(vm,"in_low_power_mode",False)), 2)
        except Exception:
            pass
        _close_keyboard(vm)
        raise


def stop(vm):
    try:
        _close_keyboard(vm)
    finally:
        _player_stop(vm)
