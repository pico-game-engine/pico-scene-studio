# Pico Scene Studio 2.0.0-beta.1

First C++ desktop editor beta for Linux, macOS and Windows. Create 2D and 3D games with ten starter projects, a model and billboard editor, visual rules, desktop Play and offline help.

- Organize library assets into local categories and filter them alongside Favorites.
- Edit static meshes in Blender 5.0 or newer through the bundled Picoware bridge and review the result with Undo.
- Bake animated billboards in Studio or Blender, preview and replace placed models, and check sampled frame memory. Billboard saves catch empty sheets and flag stale bakes.
- Reopen recent work, recover unsaved scenes and browse project rooms.
- Check PicoCalc compatibility, export a playable game or archive an editable project.
- Confirm the final filename before overwriting scenes and assets. SD apps use a Game_ prefix to avoid firmware module conflicts.

The target is Picoware MicroPython on PicoCalc with Pico 2 W. Textured meshes and roads require the C++ export path. Desktop rendering times and memory estimates do not establish device capacity. USB installation requires mpremote. GPU rendering requires desktop OpenGL 4.3. Use CPU on macOS.
