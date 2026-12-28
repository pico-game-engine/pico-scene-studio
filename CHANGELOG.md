# Pico Scene Studio 2.0.0-beta.1

First C++ desktop editor beta for Linux, macOS and Windows. Start with one of four empty presets or make a copy of one of 17 editable examples. Open the offline guide with F1.

## Games and editors

- Start a 3D scene, 2D tile map, point-and-click adventure or rhythm game. Combine different levels in Game Flow and carry items and checkpoints across them.
- Explore A Slightly Dead King, King Rebuilt, Candlelight and Moon Vault. Place characters and hotspots, write branching dialogue, animate scenes and debug interactions.
- Paint sprites and animation frames, layer backgrounds, render 3D models into sprites and design bitmap dialogue fonts.
- Generate assets with sliders, presets and nodes. Preview Extrude, Inset and Bevel on the model, use selection-specific pie menus and undo a drag in one step.
- Use the Node Editor to search across rooms, connect actions and debug rules. Configure project controls and edit reusable cutscenes.
- Create music, effects and beatmaps in Audio Studio. Try the seven-lane Beat Foundry example. Live MIDI depends on the platform backend.

## Projects and delivery

- Upgrade older projects into a new folder. Preview archive restores, recover interrupted work and share editable ZIPs.
- Package games with separate SD data. Precompile the player with a compatible mpy-cross and check the result in Build Output.
- Use the MCP interface for structured editing, previews, validation and export. Device operations require explicit access.

- Organize library assets into local categories and filter them alongside Favorites.
- Edit static meshes in Blender 5.0 or newer through the bundled Picoware bridge and review the result with Undo.
- Bake animated billboards in Studio or Blender, preview and replace placed models, and check sampled frame memory. Billboard saves catch empty sheets and flag stale bakes.
- Reopen recent work, recover unsaved scenes and browse project rooms.
- Check PicoCalc compatibility, export a playable game or archive an editable project.
- Confirm the final filename before overwriting scenes and assets. SD apps use a Game_ prefix to avoid firmware module conflicts.

## Beta requirements and known limits

- The main hardware target is Picoware MicroPython on PicoCalc with Pico 2 W. Install Python 3 for adventure playback and previews, a compatible mpy-cross for standalone adventure export, and mpremote for USB installation. Check the offline packaging guide before installing.
- Keep backups of original projects and saves. The beta packages are unsigned for public distribution. GPU rendering requires desktop OpenGL 4.3. Use CPU on macOS. Textured meshes and roads require the C++ export path.
- Device memory and timing depend on the game. Previous PicoCalc audio tests encountered intermittent USB stalls. The cause remains open. Physical speaker synchronization, sustained playback and MIDI reconnect still need hands-on verification.
