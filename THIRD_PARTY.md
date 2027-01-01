# Pico Scene Studio dependencies

- Pico Game Engine, revision 67b0da9fbecf75654688e0e87df6121c62adaddb, compiled into Studio. See LICENSE and https://github.com/pico-game-engine/pico-game-engine
- Qt 6 Core, Gui, Widgets, Network and Multimedia, including platform and multimedia plugins. See https://www.qt.io/licensing and the Qt license files supplied with the distribution.
- libarchive handles ZIP output. See https://www.libarchive.org/ and the included notices.
- zlib handles compression. See https://zlib.net/ and the included notice.
- Picoware Mesh and Billboard Export 1.6.0 by Sprite3D Tools and Picoware contributors, GPL-3.0-or-later. Studio embeds the Picoware extension ZIP including billboard facing metadata support with its Python source and license from Picoware tools/blender_picoware_ai. Blender 5.0 or newer is installed separately.
- Optional [libopenmpt](https://lib.openmpt.org/) decodes tracker pattern data and playback timing.
- Optional [Game Music Emu](https://github.com/libgme/game-music-emu) renders generated VGM register logs.
- Optional [ALSA](https://www.alsa-project.org/) provides Linux MIDI sequencer ports.
- [RtMidi](https://github.com/thestk/rtmidi) provides live MIDI for the Windows and macOS packages and optional Linux builds. See the [RtMidi notice](https://github.com/thestk/rtmidi/blob/6.0.0/LICENSE) included in `licenses/RtMidi.txt` in the installed package.
- Adventure playback, debugging and dialogue previews use a separately installed Python 3 interpreter. The MicroPython compiler `mpy-cross` is a separate tool used for game exports.
- The optional USB installer runs a separately installed mpremote executable.

Bundled Sprite3D models come from the [Pico Game Engine Studio library](https://github.com/pico-game-engine/studio/tree/5434be5bce533734b5f3fdff8fd6479db2ecc507/library) and Studio starter projects. Imported models remain in the user's library and scenes.
