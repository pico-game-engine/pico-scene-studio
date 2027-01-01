# Contributing to Pico Scene Studio

Pico Scene Studio is a C++ desktop editor (Qt 6) for building, testing and
sharing 2D and 3D games for Picoware, targeting PicoCalc with Pico 2 W.

Before changing any UI, read [AGENTS.md](AGENTS.md). It covers editor design,
entry points, draft preservation, New Game presets, Construction Kit rules,
editor/MCP parity and help updates. Keep changes scoped to the task.

## Build from source

Requirements:

- Git, CMake 3.20+, a C++17 compiler
- Qt 6.5+ with Widgets, Multimedia and Test
- libarchive and zlib

```sh
git clone https://github.com/pico-game-engine/pico-scene-studio.git
cd pico-scene-studio
```

The first configure downloads Pico Game Engine at
`67b0da9fbecf75654688e0e87df6121c62adaddb`. For an offline build, pass
`-DFETCHCONTENT_SOURCE_DIR_PICO_ENGINE=/absolute/path/to/pico-game-engine`
to CMake. The basic editor starts without Python.

### Platform setup

- **Linux** — On Arch: `sudo pacman -S --needed base-devel git cmake qt6-base
  qt6-multimedia libarchive zlib`. Add OpenGL/EGL development libraries for a
  desktop GPU. Run `./start-editor.sh`.
- **macOS** — Install Xcode Command Line Tools, then
  `brew install cmake qt libarchive` and run `./start-editor.sh`.
- **Windows** — Use Visual Studio 2022 with Desktop development with C++, Qt
  MSVC x64 and vcpkg. Set `VCPKG_ROOT`, run
  `vcpkg install libarchive:x64-windows zlib:x64-windows`, then
  `start-editor.cmd` from an x64 Qt developer prompt with the Qt bin folder on
  PATH and `CMAKE_PREFIX_PATH` set to the Qt installation.

### Common build commands

Use the same toolchain and Qt configuration as your launcher:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist/stage
```

`start-editor.sh` (and the Windows launcher) detect the build directory and
parallel level automatically; do not hardcode a job count.

## Optional dependencies

- **RtMidi** — Windows and macOS live MIDI. CMake looks for its package, header
  or library. Use `-DSTUDIO_USE_RTMIDI=ON` to require it explicitly, including
  on Linux. Without a live backend, file editing and the on-screen keyboard
  remain available.
- **libopenmpt** and **libgme** — tracker playback and register-based
  emulation. **ALSA** on Linux — live MIDI. On Arch these are `libopenmpt`,
  `libgme` and `alsa-lib`. Reconfigure after installing them.
- **Python 3** — adventure Play, debugger, cutscene scrubbing and font
  previews. The release checks use Python 3.11; Studio runs bundled scripts with
  an isolated interpreter and needs a writable temporary folder.
- **`mpy-cross`** — standalone adventure export and precompiled players. The
  beta checks use `mpy-cross==1.29.0.post2` (MicroPython bytecode v6.3):
  `uv tool install mpy-cross==1.29.0.post2`.
- **`mpremote`** — USB installation only (`brew install mpremote` on macOS, or
  `uv tool install mpremote`).

Restart Studio after changing PATH.

## Tests

```sh
ctest --test-dir build -C Release --output-on-failure
```

Useful targeted checks:

- From a fresh extraction of a Honeybound board package, run the Picoware
  desktop MicroPython binary with `-X heapsize=768k /path/to/studio/tests/honeybound_sim.py /path/to/Picoware <app-module>`.
  Use the filename under `picoware/apps/games` without `.mpy` as the module.
  The replay checks the five courses, the boss, cached rendering, checkpoint
  resume, jump height, braking on flat and raised ground, directional sprites
  and patrol interpolation. For a targeted check, append
  the path to a Clover Hollow recording from Play Inspector. Use Enter or J
  for a stationary jump with at most one press or release per 20 ms tick.
  The simulator compares position, grounded state, camera, HP and score at
  each tick and reports the first mismatch. Run in an isolated extraction
  because the game writes checkpoints.
- Test the full [Honeybound project route](help/05-play.html#project-route) with
  `build.play` and `{"example":"honeybound"}` as the route. Preview each target
  first. Set `PICOWARE_ROOT` to the absolute checkout path for the simulator.
  The editor uses a temporary SD root and in-memory progress. Check 59 points
  and an empty difference. Device testing requires explicit USB authorization,
  matching installed files, both preview digests and the same port.
  Keep the independent simulator assertions above when changing this route.

- `python3 tests/check_release_tools.py <editor-executable>` — adventure
  playback, font, cutscene scrubbing, debug restart/cleanup and package checks.
- `python3 examples/play_examples.py <editor-executable>` — example
  workflows on temporary copies.
- `python3 tests/rebuild_king.py <editor-executable> <output-dir>` —
  rebuilds A Slightly Dead King from the blank adventure preset.
- `python3 tests/check_mcp_delivery.py <editor-executable>` — delivery,
  breakpoints, clip edits, replay and standalone ZIPs.
- `python3 tests/blender_roundtrip.py` — Blender bridge (Blender on PATH, or
  append its executable path; `--interactive` checks a real window).

Native package checks: `--check-install` verifies startup, and
`--check-rtmidi` verifies that the RtMidi backend initializes (zero ports is
fine, no board required). `gameplay-parity` needs a Picoware/MicroPython
simulator checkout.

## Packaging

The desktop workflow builds a Linux x86-64 AppImage, macOS app ZIP and
Windows x64 ZIP. Packages are unsigned beta builds. A package is ready for its
platform only after its native checks succeed.

- Windows/macOS staging: configure with `-DSTUDIO_DEPLOY_QT=ON`.
- Linux AppImage: install squashfs-tools, then
  `sh packaging/appimage.sh build dist/Studio.AppImage /path/to/runtime-x86_64`.
  The script verifies the type 2 runtime checksum; review and update the pin
  when the upstream continuous release changes. Build Linux artifacts on the
  oldest supported distribution and test them on a clean desktop.

Keep merge and publish criteria separate from pull-request checks.

## Local MCP server

Launch the built executable directly from an MCP client with an existing
working directory:

```json
{
  "mcpServers": {
    "studio": {
      "command": "/absolute/path/to/pico-scene-studio",
      "args": ["--mcp", "/absolute/path/to/game-workspace"]
    }
  }
}
```

Ask for `tools/list`, then follow the [MCP guide](help/51-mcp.html). Save
edits before ending the process.

- `--mcp-device` is for trusted clients that need PicoCalc installation;
  choose a port and confirm the preview digest.
- `--mcp-ui` lets a trusted local client operate the editor through commands,
  keys and pointer events. It can open dialogs, access other paths and
  invoke external actions.
- For live MIDI, use virtual input for hardware-free tests. Physical ports
  require a trusted client launched with `--mcp-device` and explicit port
  selection.

Editor and MCP must share commands, validation and state changes. Ship both
together for any new capability; see [AGENTS.md](AGENTS.md).

## Project layout

- `scene/` — editor, runtime, MCP and project code.
- `desktop/` — desktop engine used by Play.
- `tests/` — C++ and Python checks.
- `help/` — offline guide; update the matching article in the same change
  when C++ scene-editor behaviour changes, using editor labels and a short
  numbered example.
- `examples/` — editable example games.
- `packaging/` — desktop packaging scripts.
- `library/` — bundled assets.

## Contribution guidelines

- Keep New Game presets and new levels empty; put authored content in
  Examples. Verify the saved project and first frame of Play.
- Preserve drafts when hiding panels or switching tools; test switching,
  hiding, reopening, cancelling and applying in the running editor.
- Add a discoverable MCP operation for every editor capability, routed through
  the same command and validation.
- Do not commit generated build output (`build/`, `out/`, `stage/`,
  `packages/`).
- Studio uses the GNU GPLv3 license. See [THIRD_PARTY.md](THIRD_PARTY.md).
