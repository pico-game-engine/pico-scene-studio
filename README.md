# Pico Scene Studio

**2.0.0-beta.1** — a C++ desktop editor for building, testing and sharing 2D and 3D games for Picoware (PicoCalc / Pico 2 W).

![Pico Scene Studio with a sample project](help/images/new-game.png)

## What it does

Build 3D scenes, 2D tile maps, point-and-click adventures and rhythm games, connect levels in Game Flow, and package playable games for PicoCalc — all from one editor, with an offline guide (press **F1**) and a Model Context Protocol (MCP) interface for structured editing.

## Features

- **Scene editing** — 3D rooms, terrain, city blocks, props, transforms, Quad View, and a procedural asset generator.
- **Adventures** — rooms, sprites and animation, branching dialogue, cutscenes, and a debugger (F7).
- **Gameplay** — Node Editor with triggers, conditions, actions, subgraphs and Game Flow; items, checkpoints and reusable presets.
- **Audio** — Audio Studio for music and sound effects, MIDI/tracker import, live MIDI and beatmaps.
- **Delivery** — Check Game Compatibility, package a player ZIP, install over USB, export C++ headers, and archive editable projects.
- **Examples** — 17 editable games, including *A Slightly Dead King*, *King Rebuilt*, *Candlelight* and *Moon Vault*.

## Install

Download the beta from [GitHub Releases](https://github.com/pico-game-engine/pico-scene-studio/releases). Packages are unsigned beta builds for Linux (AppImage), macOS and Windows (x64 ZIP).

- **Linux** — mark the AppImage executable and run it (or `APPIMAGE_EXTRACT_AND_RUN=1` if FUSE is unavailable).
- **macOS** — extract the ZIP and open the app. CPU rendering is used on macOS.
- **Windows** — extract the whole ZIP and run `bin\pico-scene-studio.exe`, keeping DLLs and plugins alongside it.

For adventure Play and previews install Python 3; standalone adventure export needs a firmware-compatible `mpy-cross`; USB installation needs `mpremote`. Building from source, testing and packaging details are in [CONTRIBUTING.md](CONTRIBUTING.md).

## Screenshots

![Adventure room](help/images/adventure-start.png)

![Node Editor](help/images/node-editor.png)

![Audio Studio](help/images/audio-studio.png)

![Mesh tools](help/images/mesh-pie.png)

## Links

- [Offline guide](help/00-start.html) · [Example games](help/52-example-games.html) · [Release notes](CHANGELOG.md) · [Contributing](CONTRIBUTING.md)














