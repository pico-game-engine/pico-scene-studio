"""Run one display profile with Picoware's desktop MicroPython.

Set STUDIO_BOARD_CAPTURE to an empty folder for studio-tests --boards.
From that folder run this script with the Picoware source root and a board
ID. This exercises the display renderer and player, without emulating RAM,
storage limits, input devices or firmware-specific modules.
"""
import sys

root = sys.argv[1]
profile = int(sys.argv[2])
sys.path.insert(0, root + "/src/MicroPython")
sys.path.insert(0, root + "/simulator/hardware")
sys.path.append(".")
import sim_runtime

sim_runtime.configure(root, ".", "", 1, "desktop", 0, True, False, False, False,
                      "", _network_mode="offline", _audio_mode="silent")
import picoware_boards as boards

# Use the ID before importing Draw. Some displays have no simulator CLI alias.
boards.BOARD_ID = profile
from picoware.gui.draw import Draw


class Manager:
    draw = Draw()
    button = -1
    audio = None

    def back(self):
        raise AssertionError("Unexpected exit")


def check_palette(app):
    if not app._levels:
        return
    buf = manager.draw._buffer
    values = set()
    for i in range(0, len(buf), 2):
        values.add(buf[i] + 256 * buf[i+1])
        assert len(values) <= app._levels
    assert len(values) > 1


manager = Manager()
size = (int(manager.draw.size.x), int(manager.draw.size.y))
assert size == boards.get_display_size(profile)
print(profile, size)
names = ["AutoTiles", "AutoRoom", "GrayTiles"]
if profile != 22:  # Cardputer Zero is a display preview only.
    names.append("Fixed" + str(profile))

for name in names:
    game = __import__(name)
    assert game.start(manager)
    assert game.TARGET_SIZE == (size if name.startswith("Fixed") else None)
    if profile in (12, 17) or name == "GrayTiles":
        assert game._levels == (2 if profile in (12, 17) else 4)
    check_palette(game)
    if name != "AutoRoom":
        assert game._screen["kind"] == "menu"
        for key in (game.BUTTON_DOWN, -1, game.BUTTON_UP, -1, game.BUTTON_CENTER, -1):
            manager.button = key
            game.run(manager)
        assert game._mode == "walking"
        check_palette(game)
    if "--capture" in sys.argv:
        manager.draw._screenshot_host(name + str(profile) + ".bmp")
    game.stop(manager)
    print(name, "ok", game._safe)

if profile == 9:
    import Fixed3
    try:
        Fixed3.start(manager)
    except ValueError as error:
        assert "Automatic" in str(error)
    else:
        raise AssertionError("A fixed 320 by 320 package accepted a 240 by 135 screen")
