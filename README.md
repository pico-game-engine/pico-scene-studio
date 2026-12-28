# Pico Scene Studio

**2.0.0-beta.1** · A C++ desktop editor for building, testing and sharing 2D and 3D games for Picoware.

![Pico Scene Studio with a sample project](help/images/new-game.png)

## Try the example games

Choose **Project → Examples… → King Rebuilt → Create Copy** for the [complete adventure project](examples/KingRebuilt/KingRebuilt.picoproject) made with the blank adventure preset. In the Throne Room, switch **Interactions** to **Opening, endings and hints**. Double-click **Opening** to edit the cast’s reactions. Press **F9** to see them. The [offline guide](help/65-first-adventures.html) covers two smaller projects and how to share an editable copy or a player ZIP.

Choose **Project → A Slightly Dead King…** or run `./start-editor.sh --king` for the [eight-room adventure](help/55-king.html). Walk with the arrows and press Enter to interact. Press **M** to look around, move the magnifying glass with the arrows and press Enter for a comment. Desktop Play uses Python 3. **Dialogue…** edits conversations and **Build PicoCalc…** packages the game with `mpy-cross`.

For a small editable art project, choose **Project → Examples… → [Candlelight](help/52-example-games.html#candlelight)**. Walk behind the middle candle, edit the linked flames, paint the skyline and try the [Bitmap Font Designer](help/58-bitmap-font.html). Try [Lumen’s birthday puzzle](help/60-dialogue.html) to preview dialogue, add a reply, combine wax and a wick, and test a remembered choice. The source is in [examples/Candlelight](examples/Candlelight/Candlelight.picoproject).

Press **F7** in an adventure to [debug a puzzle](help/63-adventure-debug.html). Click a node number to break there, inspect the live inventory, then step through the effects. Test flags and items never touch a game save.

Choose **Project → Examples… → [Moon Vault](help/62-mixed-gameplay.html) → Create Copy**. Press **F9** to take a key from an adventure into a 3D dungeon, solve a tile maze and return to a new conversation. Edit the transfers and checkpoints in **Node Editor → Game Flow**.

To [build an adventure](help/56-adventure.html), choose **Project → New Game… → 2D Point and Click Adventure**. The Start room opens directly onto an empty screen. The blank preset supplies no artwork, title screen or permanent HUD. Choose **Player animation** in the **Sprites** group and paint one pose to see your player in **Play Room**. Import a PNG with **Background**, drag a **Character** or **Object** into the room and choose **Sprite and animation…** to paint frames. Use **Walk Area** to set the floor and starting position, **Hotspot** to add an interaction and **Exit** to link rooms. **New Room** beside the room tabs adds levels. In **Node Editor**, use **Interactions** to edit the selected action and **Game Flow** to connect adventure rooms with tile maps and 3D scenes. Search with **Ctrl+F**, then use **F3** and **Shift+F3** to cycle through results. Use **Ctrl+Shift+F** to [search every room, follow wires and arrange nodes](help/23-node-editor.html#project-search). The [MCP guide](help/56-adventure.html#mcp) covers the same workflow.

To [write an opening and three endings](help/64-adventure-story.html), choose **Opening, endings and hints** above the first room’s list. The [rebuild test](tests/rebuild_king.py) uses public Studio commands to recreate the King from an empty preset. Run `python3 tests/rebuild_king.py build/pico-scene-studio build/KingReview` with a new output directory to keep the editable archive, walkthrough inputs and PicoCalc ZIP. Packaging needs mpy-cross.

Choose **Project → A Slightly Dead King Project…** to make an editable copy, or open [King.picoproject](examples/King/King.picoproject) with **File → Open…**. In the Adventure tab, select **Candles → Take some wax** to see how a dialogue choice gives Pip an item. Follow it to **Royal Kitchen → Chopping block → Use Wax**. **F5** tests the current room and **F9** starts the complete game. See the [project walkthrough](help/55-king.html#project).

Choose **Project → PicoTennis Example…** to make an editable copy of [PicoTennis](examples/PicoTennis/PicoTennis.picoproject). Press **F9** for the three-court tour. Use **Enter** to serve and **Left / Right** to line up your return. See the [controls and editor walkthrough](help/52-example-games.html#tennis).

Open [Locked Chest](examples/Locked%20Chest/Locked%20Chest.picoproject) and choose **Play Game**. Start the level, press **E** and listen for the locked sound. Walk forward to collect the key, then press **E** again. The lid lifts, sparks appear and you receive Gold. After 1.5 seconds, press **Enter** to follow the [Game Flow inventory check](help/34-game-flow.html#branch) to **Treasure collected**. [Inspect both branches](help/23-node-editor.html#outcomes) in Object Nodes.

In the Throne Room choose **Adventure → Cutscene Editor** to [scrub the transformation and edit the shared wax and ticket reward](help/61-adventure-cutscenes.html). At 1080 ms the sprite changes with a flash, particles, camera shake and a chime.

Try the [cutscene editor](help/54-cutscenes.html) with [Sun Key](examples/Sun%20Key.picoscene) in 3D, [Star Courier](examples/Star%20Courier.picoscene) in 2D or [Boot Tax](examples/Boot%20Tax.picoscene) for third-person dialogue with wide shots and close-ups. Press F5 to play, then Enter on the tile title. Press Enter during any introduction to skip. Right-click **Play cutscene** in Scene rules to edit the sequence.

The [example guide](help/52-example-games.html) covers the sample scenes and the [Courier prefab](examples/Courier.picoprefab). [Exit Run](examples/Exit%20Run.picoscene) uses a key and a locked gate to demonstrate [custom tile objectives](help/11-tile-games.html#goal). Open [Gem Patrol](examples/Gem%20Patrol.picoscene), press **F5**, **Enter**, then Right twice. Scout deals 20 damage. Stop and Shift + right-click Scout to edit its sprite and behavior. Scout and Guard share a Bump sound, so changing one effect updates both.

Try the [Construction Kit examples](help/52-example-games.html#kit) for tile patrols, two-level quests, independent guard health and arena weapons. The [MCP guide](help/51-mcp.html#kit) shows the matching tool calls.

Try [Firefly.mid](examples/Audio/Firefly.mid) at 125 ms and [Crystal.mid](examples/Audio/Crystal.mid) at 60 ms in the Music and Sound FX tabs. [Skyline.xm](examples/Audio/Skyline.xm) contains Cloud Run's lead and bass. Choose **Track 1** at 120 ms to recover the game melody. See the [MIDI and tracker guide](help/50-midi.html#sources) for controller lanes and chiptune previews.

To play the examples through [local MCP tools](help/52-example-games.html#mcp), run the following command from the source folder with your editor path. The script works on temporary copies, checks game builds, previews and undoes edits, and reports the active clips.

```sh
python3 examples/play_examples.py build/audio/pico-scene-studio
```

## Build a connected 3D adventure

Open [Beacon Run – Harbor](examples/Beacon%20Run%20-%20Harbor/Beacon%20Run%20-%20Harbor.picoproject) and follow the [three-room walkthrough](help/39-beacon-run.html). Use **Project → World Map…** for doors and entrance points. The Node Editor includes room memory, quests, sight cones, a collision box editor and keyframe tracks for props and cameras. **Check Game Compatibility** lists each room’s largest assets.

## First game

1. Choose **Project → Examples…** and select **Gem Trail** or **Beacon Run**.
2. Choose a new project folder and click **Create Copy**. Press **F5** to play. Press **Stop** to return to the editor.
3. Choose **Build → Check Game Compatibility**. Then use **Package Game…** for a player ZIP, **Install on PicoCalc…** for USB, or **Project → Archive Project…** for an editable copy.

Choose **Help → First game walkthrough…** for a guided 3D project. The [node and UI walkthrough](help/40-studio-workflows.html) covers typed function calls, graph diagnostics, action breakpoints, patrol routes and HUD and panel layers.

Press **F1** for the [offline guide](help/00-start.html). See [recovery and recent projects](help/28-project-tools.html), [project tools](help/29-project-browser.html), [release notes](CHANGELOG.md) and the [Studio roadmap](ROADMAP.md) for editor, MCP, gameplay, audio and MIDI progress. The [creative independence plan](ROADMAP.md#creative-independence) tracks the work needed to rebuild **A Slightly Dead King** from a blank project using Studio alone.

### Compose a soundtrack

Open [Gem Audio](examples/Gem%20Audio.picoscene) and press **F5**, then **Enter**. Walk three steps right to hear the pickup effect. Choose **Gameplay → Audio Studio** to [write a melody, draw an effect and export a WAV](help/43-audio-studio.html). The SD game keeps compact tone sequences. Timing on physical boards still needs verification.

### Try branching sound effects

1. Open [Gem Signals](examples/Gem%20Signals.picoscene), press **F5**, then **Enter**. Walk three steps right to collect a gem. Listen for Coin.
2. Take another step within three seconds. The Ready sound plays and cancels the timer. After the second pickup, stand still for three seconds to hear TooLate and see **Time expired**.
3. Collect the last gem. Crystal plays as the music stops. Open **Gameplay → Node Editor** to inspect the two branches, or right-click a sound node and choose **Open Audio Studio**.

The scene uses [shared signal inputs](help/23-node-editor.html#share) and the [Signal or timeout](help/49-subgraphs.html#outcomes) preset. An agent can use [MCP tools](help/51-mcp.html#ports) to edit the same graph.

### Reuse one function with two soundtracks

Open [Gem Rewards](examples/Gem%20Rewards.picoscene). Collect the first three gems to hear Loop and Coin. The last pickup calls the same function with Victory and Crystal. In the Node Editor, right-click either **Call function** node and choose **Call arguments** to change its [Music and Sound FX inputs](help/49-subgraphs.html#audio).

For a reward with several outcomes, insert **Mechanics → Item reward** in the Node Editor. Open the `pickupReward` subgraph and right-click `grantReward` to [route its integer result](help/49-subgraphs.html#integer). The call keeps its item, quantity and Sound FX inputs. **Save Group** includes the nested functions and exits for reuse in another level.

### Try moving props and collisions

Open [Sky Ferry](examples/Sky%20Ferry.picoscene) to ride a moving platform and collect a key. Press **Down** to open the shop menu, or **E** then **Up** to jump forward. The [walkthrough](help/38-sky-ferry.html) covers prop functions, collision masks, state transitions, third-person cameras, particles, panels and profiling.

Open [Cloud Run](examples/Cloud%20Run.picoscene) for layered maps, remappable inputs, gravity, jumping, animation states, camera moves and reusable reward nodes. Try [Round Trip](examples/Round%20Trip.picoscene) for obstacle avoidance and waypoint patrols. The [walkthrough](help/37-game-mechanics.html) includes a live breakpoint and single-step example.

Open [Switchyard](examples/Switchyard.picoscene) and press **F5**. A moving crate trips the gate and changes the health bar. Press **E** to send a key, then walk forward to collect it. The [Switchyard guide](help/36-live-props.html) covers NPC movement, [prop prefabs](examples/Courier.picoprefab), HUD design, audio tracks, live node tracing and streaming budgets.

### Try object and inventory nodes

- In [Shield Practice](examples/Shield%20Practice.picoscene), press **E** three times to break the Scout’s shield and earn a Coin. Open **Gameplay → Node Editor → Scene rules → Subgraphs → Open subgraph → takeDamage** to edit the [mechanic shared by both characters](help/49-subgraphs.html).
- In [Twin Locks](examples/Twin%20Locks.picoscene), press **F5** and use **E** twice. A flag and an item unlock the gate. Click **Hide prop → Pick in view** in Scene rules to retarget it.
- In [Market Day](examples/Market%20Day.picoscene), press **F5**, **Enter**, then Right. Choose **Trade** to spend two coins and save, or **Leave** to respawn. Restart and step down to load the trade. [Walk through both games](help/35-gameplay-nodes.html).

### Try the timed gate

1. Open [Timed Gate](examples/Timed%20Gate.picoscene) with **File → Open…**. Choose **View → Play Inspector** and return focus to the canvas.
2. Press **F5**, then **E**. The crate opens the gate for five seconds. Press **E** again to reset the countdown and watch the `uses` counter increase.
3. Walk straight through the gate to the key. The game displays “You made it!” Press **Enter** to restart.

For a 2D challenge, open [Beat the Clock](examples/Beat%20the%20Clock.picoscene), press **F5**, then **Enter**. Move right three times and wait for the five-second timer. Restart and stand still to see the Else branch. [Edit the rules](help/22-gameplay.html#clock) to change the deadline or move limit.

See [Open target](help/10-events.html#switch) and [counter rules](help/22-gameplay.html#counters) to build your own.

## Desktop packages

The desktop workflow builds Linux x86-64 AppImage, macOS app ZIP and Windows x64 ZIP candidates. A package is ready for its platform after its native checks succeed. The beta packages are unsigned for public distribution.

- **Linux** — Mark the AppImage executable and run it. If FUSE is unavailable, run with `APPIMAGE_EXTRACT_AND_RUN=1`.
- **macOS** — Extract the ZIP and open the app. CPU rendering is used on macOS.
- **Windows** — Extract the entire ZIP and run `bin\pico-scene-studio.exe`. Keep the DLLs and plugins alongside it.

Only USB installation needs [mpremote](https://pypi.org/project/mpremote/). USB installation targets PicoCalc with Pico 2 W. In [Project Settings](help/29-project-browser.html#board), choose **Automatic · use device screen** for a single Picoware MicroPython build that adapts at launch or select a fixed board. **Preview board** sets the desktop Play screen for Automatic. **Output colors** supports black and white and 4 or 16 gray levels. A 3D game requires the native engine. The compatibility check builds locally without contacting the device. Confirm actual memory use and playability on your device.

### Tools for adventures

- **Play and preview** · Install Python 3 on PATH for Play Room, Play Game, the debugger, cutscene scrubbing and font previews. The release checks use Python 3.11. Studio runs its bundled scripts with an isolated interpreter and needs a writable temporary folder.
- **PicoCalc export** · A standalone adventure needs a firmware-compatible `mpy-cross`. The beta checks use `mpy-cross==1.29.0.post2` for MicroPython bytecode v6.3. You can install that version with `uv tool install mpy-cross==1.29.0.post2` on a compatible system.
- **Verify** · Restart Studio after changing PATH. Open a copy of A Slightly Dead King and choose **Build → Check Game Compatibility**. [Build Output](help/13-packaging.html#adventure) lists rooms, images and the compiled player size. No USB connection is needed.

## Editor shortcuts, MIDI and trackers

Click a track name on a music or sound node for a searchable list, or use the matching selector in **Properties**. **Advanced** reveals the stored clip. The [named choices guide](help/23-node-editor.html#choose) covers existing items, signals and timers too.

To [share a clip across rooms](help/43-audio-studio.html#shared), save both sound nodes, open **Audio Studio → Shared clips…**, choose **Share node** on the first and **Link** on the second. **Make unique** keeps one door’s current sound when the other changes. The matching [MCP tool](help/51-mcp.html#shared) is `audio.shared`.

For a [quick soundtrack](help/43-audio-studio.html#quick), choose **Gameplay → Music → Import…**, open a MIDI or tracker file, check **Game preview** and choose **Set music & save**. The editor keeps the source tracks and conversion settings. Reopen them from the music node with **Open Audio Studio → MIDI…**. Sound FX has matching pickup and hit actions. The [MCP guide](help/51-mcp.html#save-music) covers preview, replacement, source inspection and explicit scene saving.

Use [Gameplay → Arrange…](help/43-audio-studio.html#timeline) for named patterns, rests, ties and intro loops beyond 32 steps. From MIDI, **Conversion → Arrange full take…** uses the selected single voice. **Files → Export Original MIDI…** recovers the imported file after edits. The [MCP timeline guide](help/51-mcp.html#timeline) covers `audio.arrange` and cursor preview.

Choose **Gameplay → Music** or **Sound FX** to open that draft directly. **MIDI…** and **Tracker…** use the active tab. **Scene rules** reveals **Add Node** and **Subgraphs**. Right-click a command to pin it, or use [the ribbon guide](help/42-ribbon.html#gameplay) for keyboard access and customization.

Right-click **Loop music** or **Play sound** and choose **Open Audio Studio**. Both tabs open [MIDI…](help/50-midi.html) inside the dock for recording, chip audition, WAV rendering and conversion. Roll the wheel to zoom, middle-drag to pan, and drag a piano-roll note or either edge to move or resize it. Use **Tracker…** for XM, MOD, IT and S3M. Choose a track and phrase, then **Use tones** for up to 32 steps. **Export MIDI…** keeps the full edited arrangement. The [shortcut rule](AGENTS.md) and [shortcut audit](ROADMAP.md#direct-access-audit) apply across workspaces.

## Local MCP server

Launch the built executable directly from the MCP client. Use an existing working directory. A typical client configuration looks like this.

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

Use [the installation preview](help/51-mcp.html#delivery) to inspect an app without USB access. For a trusted client that needs to install on a PicoCalc, launch with `--mcp-device`, choose a port and confirm the preview digest. The installer checks the SD copy and asks for separate checksum approvals before replacing a game or backing up an older Apps copy.

Agents can [resolve a scene graph draft](help/51-mcp.html#draft) or [recover an interrupted session](help/51-mcp.html#recovery) with preview and confirmation. For [live MIDI](help/51-mcp.html#live-midi), use virtual input for a hardware-free test. Physical ports require a trusted client launched with --mcp-device and explicit port selection.

Use [the coverage report](help/51-mcp.html#coverage) to find tools by editor command or workflow. The [delivery test](tests/check_mcp_delivery.py) creates two games, checks breakpoints and clip edits, replays both games after reopening and builds standalone ZIPs. Run it with the editor executable as its first argument. An optional second argument names an existing empty directory for the two ZIPs.

Ask for `tools/list`, then follow the [Gem Audio walkthrough](help/51-mcp.html). Save edits before ending the process. The optional `--mcp-ui` mode also allows a trusted local client to operate the editor through commands, keys and pointer events. That can open dialogs, access other paths and invoke external actions.

## Build from source

```sh
git clone https://github.com/pico-game-engine/pico-scene-studio.git
cd pico-scene-studio
```

Use Git, CMake 3.20+, a C++17 compiler, Qt 6.5+ Widgets, Multimedia and Test, libarchive and zlib. The first configure downloads Pico Game Engine at `c2461ca4ce7937045d09f427815d40c08f79904d`. For an offline build, pass `-DFETCHCONTENT_SOURCE_DIR_PICO_ENGINE=/absolute/path/to/pico-game-engine` to CMake. The basic editor starts without Python. Adventure playback and the full release checks require the [adventure tools](#tools-for-adventures).

Windows and macOS can use an installed RtMidi library for live MIDI. CMake looks for its package or header and library. Use `-DSTUDIO_USE_RTMIDI=ON` to require it explicitly, including on Linux. Without a live backend, file editing and the on-screen keyboard remain available.

CMake detects optional libopenmpt for trackers, libgme for register-based emulation and ALSA on Linux for live MIDI. On Arch these packages are `libopenmpt`, `libgme` and `alsa-lib`. Configure again after installing them. MIDI file editing, on-screen keys and modeled chip voices work without them.

- **Linux** — Install the development packages for these dependencies. On Arch use `sudo pacman -S --needed base-devel git cmake qt6-base qt6-multimedia libarchive zlib`. For a desktop GPU, add OpenGL/EGL development libraries. Run `./start-editor.sh`.
- **macOS** — Install Xcode Command Line Tools, then `brew install cmake qt libarchive` and run `./start-editor.sh`.
- **Windows** — Use Visual Studio 2022 with Desktop development with C++, Qt MSVC x64 and vcpkg. Set `VCPKG_ROOT` to the vcpkg directory. Run `vcpkg install libarchive:x64-windows zlib:x64-windows` and then `start-editor.cmd` from an x64 Qt developer prompt with the Qt bin folder on PATH and `CMAKE_PREFIX_PATH` set to the Qt installation.

To run the checks and install a local Release build, use these commands from the editor source directory. Use the same toolchain and Qt configuration as your launcher.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix dist/stage
```

For Windows and macOS package staging, configure with `-DSTUDIO_DEPLOY_QT=ON`. Linux AppImage builds use `sh packaging/appimage.sh build dist/Studio.AppImage /path/to/runtime-x86_64` after installing squashfs-tools. The script verifies the [type 2 runtime](https://github.com/AppImage/type2-runtime/releases/tag/continuous) checksum. Review and update the pin when the upstream continuous release changes. Build Linux release artifacts on the oldest supported distribution and test them on a clean desktop.

Studio uses the same [GNU GPLv3 license](LICENSE) as Picoware. See [third-party notices](THIRD_PARTY.md).

To test the optional Blender bridge, run `python3 tests/blender_roundtrip.py` with Blender on PATH or append its executable path. Add `--interactive` on a desktop to also check startup and the return trip in a real Blender window. The test closes its own disposable window.

## Editor workflows

Use **Help → View Log…** in Studio or the Asset Editor to inspect recent activity. **Help → Open Log Folder** reveals `studio.log` and its previous copy. Logs stay local and can include file paths. See [diagnostics](help/15-workspace.html#log).

In **Asset Library**, filter by **All categories** or use **Set category…** to choose or create a group. Categories are local to your Studio profile and work with search, type filters and Favorites.

To edit a mesh in Blender 5.0 or newer, check **Options → Editor Settings… → Integrations**, then select a model in the library and click **Edit in Blender…**. Studio includes the Picoware bridge. For a placed mesh, click the Blender icon beside **Asset Editor** on the **Design** toolbar. In Blender’s right sidebar (**N**), choose **Studio → Send to Studio**. Turn on **Close after send** to quit that session after a successful transfer. Save any .blend work first. See the [Blender guide](help/31-blender.html) for UV, texture and animation limits.

New games use [Project Assets](help/44-project-assets.html). Studio stores shared models, sprites, textures, animation, music, sound effects and UI in `assets/`, with scene layouts and saved groups in `graphs/`. **Project → Project Assets…** shows saved dependencies and flags unused and duplicate files. **Project → Upgrade Project…** makes a separate copy of an older project. **Archive Project…** includes the project sources. Player packages remain self-contained.

To open a saved project directly, pass its path, for example `./start-editor.sh "My Game/My Game.picoproject"`. Scene files (`.picoscene`) work the same way.

**Project → New Game…** starts an empty **3D Scene**, **2D Tile Map**, **2D Point and Click Adventure** or **Rhythm Game**. Choose a name and parent folder and click **Create Project**. **Project → Examples…** offers seventeen editable games, including **A Slightly Dead King** and **PicoTennis**. Choose **Create Copy** to work on your own version. [New Game walkthrough](help/21-new-game.html)

**3D Arena Shooter** starts Pulse Circuit, a 22 × 16 arena with two side lanes, six cover blocks and up to five armed humanoid rivals. Move with WASD, turn with Left/Right or right-drag and fire with Space or a left click. On PicoCalc use the arrows and Center. A gold X shows a hit along with the rival’s remaining HP. A red X marks a rival out. The same pulse-pistol model appears in the asset library.

Double-click a free prop in **Scene Objects** to edit its **Trigger → Condition → Action** graph. All actions on one prop share the same trigger and condition. The Node Editor follows selection in both views. Follow matching inventory links from a key to its door or use **Copy logic** and **Paste logic** to reuse a behavior. Save a reusable object event without a destination with **Save Group**, then choose **Start from… → My Presets**, select it and click **Use preset**. Object edits enter scene history immediately. Renaming a unique pickup updates local object requirements. **Check rules** flags missing local item sources.

Use **Start from…** on a free prop to link **Readable note**, **Hidden clue** and **Objective complete** through inventory items. In **Scene rules → Node Library**, choose **Configure…** to set a score, shield value or message before inserting a group. Open **Gameplay → Node Library** or **Project → Node Library** to search the category tree. In 3D, choose **Use on prop…** for an object behavior or **Insert Group** for a scene rule. Both pickers share **Favorites**, **Recently Used** and **My Presets**. [Node preset examples](help/23-node-editor.html#presets)

Choose **Project → [Input Manager…](help/53-input-manager.html)** to map an action such as Jump to Space or J in desktop Play and to J on PicoCalc. Use the same name on **Input pressed**, **Input held** and **Input released** nodes across levels.

Open **Gameplay → Node Editor** and choose **Scene rules** in 3D to connect triggers, conditions and actions in a panel below the scene or tile map. In the [Rule Explorer](help/23-node-editor.html#explorer), select an object tab or press **Ctrl+F** to find a rule by number, trigger, variable, signal or action. Click a result to focus its connected nodes. **Back** and **Forward** restore the views you visited. **Overview** shows the entire graph. Click a dropdown or value on a node to edit it. Click **+** or drag a wire to empty space to add a compatible node. Double-click a header to zoom in and press **Home** to frame all nodes. Use **Dock** to move it to another edge, or **Return to canvas** to float it. **Apply** updates the scene without closing the panel. **Resume** applies pending scene rules before continuing Play. **Revert** reloads its rules. Reopen a hidden graph with **View → Node Editor**. **Save Group…** stores selected rules under **Project groups** in the **Node Library** for new and upgraded projects. Insert a group in another project to customize an independent copy. The desktop editor saves scene rule node positions with the scene and exports the same ordered rules to PicoCalc. [Node Editor walkthrough](help/23-node-editor.html)

Chain conditions in **Scene rules** with **Properties → Combine**. Connect an **Else** node for the other outcome. Use **Gameplay → Game Settings** for the item HUD and arena values. [Gameplay node examples](help/22-gameplay.html)

Open a project and choose **Gameplay → Game Flow → Add Node → Title Menu Setup** to [connect a logo, menus, levels and credits](help/34-game-flow.html). Right-click a node and choose **Edit Logo**, **Edit Menu** or **Open Level**. Double-click to open it directly. **Play Game** follows the project graph. **F5** tests just the current scene. PicoCalc builds stream the current screen’s artwork from the app on SD.

Choose **Project → Examples… → One Room** to start a playable room. **Build → Build Picoware App…** produces a self-contained Picoware SD app for flat or terrain scenes with meshes and animated PWBB billboards. Studio automatically [bakes textured props to face colors](help/25-textures.html#picocalc) for PicoCalc and lists them in **Build Output**. The scene and library retain the textures. Copy the generated Python file to `picoware/apps/games/` and launch it under **Applications → Games**. Projects reopen their selected opening scene through **File → Open…**. [Project walkthrough](help/09-projects.html)

**Project → Examples… → Key and Door** creates a playable two-room example. Double-click a free prop in **Scene Objects** to author touch triggers, interaction prompts, item conditions, messages and room transitions. **Game Settings → HUD item indicator** displays an inventory item in a chosen corner. Desktop Play and the PicoCalc SD app remember pickups while travelling between scenes. [Events and HUD walkthrough](help/10-events.html)

**Project → Examples… → Beacon Run** creates Beacon Run. Set the first-person eye height on Player Start, pick up the key, unlock the second room and reach its animated exit beacon. Use the **Level exit** preset on any free prop to add your own completion message and restart. [3D exploration walkthrough](help/12-exploration.html)

**Project → Examples… → Gem Trail** opens Gem Trail, a playable top-down tile map. Paint walls and gems, move the player start, and edit the two animation frames for the player and each gem. Press **F5**, then **Enter**, to play. **Build → Build Picoware App…** packages the edited map, sprites, score and pickup sound into one SD app. [2D tile game walkthrough](help/11-tile-games.html)

For lower startup memory, put MicroPython’s [mpy-cross](https://pypi.org/project/mpy-cross/) for your firmware on PATH and restart Studio. **Check Game Compatibility**, **Package Game…** and **Install on PicoCalc…** use it automatically. Check **Build Output** for **Player .mpy**. Studio exports game assets separately in a matching `.dat` file. Without the compiler, tile, 3D and mixed Game Flow packages can use a `.py` player with separate assets. Standalone adventure export requires the compiler. **Build Picoware App…** keeps the single-file source export.

The SD player automatically [streams assets from storage](help/13-packaging.html#streaming) on devices without PSRAM or with less than 512 KiB of free MicroPython heap. Keep the matching player and data file together. **Test Installed Game…** reports the active mode and frame times.

**Build → Install on PicoCalc…** builds the current game, transfers it over USB, verifies the player and data on the SD card, and restarts Picoware. If either file has different contents, confirm **Replace** or choose **Cancel** to keep it. If an older Apps copy could hide the new game, **Back Up and Install** keeps that copy under a backup name after verification. Open **Applications → Games** and select the name shown in **Build Output**. Names that lose characters during conversion, such as `Moon Run`, receive a stable suffix. The USB command needs `mpremote` on your computer (`brew install mpremote` on macOS or `uv tool install mpremote`). [USB installation walkthrough](help/14-usb-install.html)

**Build → Package Game…** builds a ZIP for Picoware MicroPython on PicoCalc (Pico 2 W). Send the ZIP to a player. They unzip it and copy both the player and the matching `.dat` file into the SD card’s `picoware/apps/games/` folder. **Build → Build Output** shows which scenes were included, where the package was saved, or which object needs attention. [Packaging and installation walkthrough](help/13-packaging.html)

Press **F1** or choose **Help → Scene Studio Guide** to open the offline manual docked on the right. Use **Dock** to move [Help](help/15-workspace.html#dock-help) to another edge, or **Return to canvas** and **Detach window** to read it separately. Browse Contents or search the article text for a task, tool or shortcut. The guide includes examples and screenshots from the editor.

Studio starts with an empty **Untitled** level. Open **Project Explorer** beside its tab to add assets, save your work with **Create project…**, or open an existing game. Use **+** for another blank 3D level. [Organize levels into groups](help/29-project-browser.html) without changing their filenames or gameplay links. The view selector also offers **2D Layout**, **Split** and **Quad View**. Right-click a prop for its pie menu or open the selection label on the canvas for exact values. [Canvas overlays and pie menus](help/15-workspace.html)

Use **File → New** for an empty scene. Click **Add Asset**, choose a sprite in **Asset Library** and click **Add to scene**, or double-click it. Drag its footprint in the layout or edit X, Y (height), Z, rotation and scale in the inspector. The gold arrow sets the player start. Scroll over the layout to zoom around the pointer. Drag empty space or middle-drag anywhere to pan. The 2D toolbar offers **Zoom In/Out** around the view center, **Frame Selection**, **Frame Scene**, **Full Map**, and **Show Grid**. Frame Selection fits the selected objects or player start. Frame Scene includes all objects and the start. Full Map restores the world bounds. Click an asset in either view to select its instance. Choose **Move**, **Rotate**, or **Scale** above the views. Drag a labeled arrow to move along its world axis (X/Z in the map, X/Y/Z in the preview), a colored ring to rotate about world X (red), Y (green), or Z (blue), or a colored square to scale along the object’s local X, Y, or Z axis. Drag the gold center square diagonally up-right to scale all dimensions proportionally. In the top view the separate Y grip adjusts height. The inspector and right-click transform dialog also accept exact scale values for each axis. Drag inside the rotation gizmo, between the rings, for free trackball rotation. The inspector and right-click transform dialog accept exact X, Y, and Z angles. Existing scenes open with their original Y rotation. Both views and the inspector update as you drag. In the 3D preview, drag the asset sideways or up and down. Hold **Shift** before dragging to keep its height fixed and move it across the ground plane. Drag upward to move it away from the camera, downward to bring it closer. Right-click it to edit its transform, replace its sprite, duplicate it or remove it.

Drag an asset from the library onto the layout or the 3D scene to place it at the pointer. To repeat a prop or a group, **Ctrl-drag** a selected object with the Move tool. Release to leave the copies selected. **Ctrl+D** also duplicates the selection, and **Delete** removes it when a viewport or the scene list has focus. Both commands are in **Edit**. City roads and lots use their grid placement tools.

Choose a spacing from **Snap** in the top strip to align placement and movement to the world grid. Both views share the setting. Axis rotation then moves in 15° steps. Choose **Off** for free movement, or enter an exact value in the inspector at any time. Press **F** in a viewport to frame its selection. **Edit → Undo / Redo** reverses or reapplies an edit, including an entire drag or group duplication in one step.

Choose **Box Select** and left-drag a rectangle, or choose **Lasso Select** and draw a loop. Both are in the **Select** menu above the canvas. **B** toggles between your last selection tool and your last transform tool. It starts with Box Select and Move. A new drag replaces the selection, **Shift** adds, **Ctrl** subtracts, and **Esc** cancels a drag. From any tool, **Ctrl + right-drag** draws an additive lasso and **Ctrl + Shift + right-drag** subtracts. Box and lasso selection in the layout include overlapping footprints. In shaded and wireframe modes, clicking a mesh picks the upper surface. The 3D and quad views select visible object pixels, including in Play. Highlights and the scene list stay in sync. Switch to **Move** to drag selected free props together. Grid placements keep their addresses. Inspector X/Y/Z edits move the free props together by an exact amount. Rotation, scale and reset edit the active object identified in Transform. **Remove** acts on the whole selection.

Use **Edit → Arrange** to align free props to the active X, Y or Z, distribute their origins evenly along any axis, or rotate and scale the selection around its average position. Groups containing billboards support Y rotation only. **Edit → Visibility** hides, isolates or locks objects during editing. Both menus also appear under **Select**. [Arrange and protect a row of crates](help/19-arrange.html) · [Align heights and tilt a group in Quad](help/20-arrange-3d.html)

Choose **Design → Asset Editor** to [model a prop](help/24-asset-editor.html), [paint a texture](help/25-textures.html), [animate parts](help/26-animation.html) or [draw and bake a billboard](help/27-billboards.html) directly in the scene editor. Select a free prop first to edit a copy in place. **File → Save Project…** writes a Sprite3D mesh with its matching `.editor` file and any UV and texture files. **File → Save to Library and Return to Scene** adds the copy to the library and applies the selected scope. **File → Export…** writes game files.

In a 3D room, use **Terrain → Terrain Editor…** to generate a walkable object. Choose **Save Terrain to Library…** to reuse it. Drag copies into a room, move, rotate or scale them and sculpt each independently. Play and the PicoCalc SD app use the highest surface at each position. Start with **16 × 16** and check performance on the device. [Terrain guide](help/33-terrain.html).

Right-click in **Asset Library** and choose **Generate Asset…** to browse 60 built-in models in ten categories. Choose **Build with Nodes** to combine models, primitives and repeated groups. Expose controls in the Inspector and save a preset under **My generators**. Select a thumbnail, lock the parameters you want to keep and click **Generate Batch**. Drag a result into the scene or use **Save to Library** to keep its recipe. **Bake to Mesh** switches to ordinary modeling tools. See the [procedural generator](help/32-generator.html).

The searchable **Asset Library** contains bundled sprites and your imports. [Right-click an asset](help/01-assets.html#menu) to place, edit, duplicate or organize it. **Delete from Library…** always asks for confirmation. It removes only the custom library entry and its preferences. Existing scene objects and original import files stay intact. **Import assets…** accepts PicoGTA mesh files (`.sprite3d`), UV maps (`.uv`), and textures (`.rgb565`). Keep companion files together with their original names. Studio validates [Blender texture bundles](help/01-assets.html#atlas) and preserves UV maps before an image is assigned. Choose a mesh to import its available skins, or choose one texture to import just that variant. Meshes without materials use their face colors. Imports persist across editor sessions, and saved scenes embed the assets they use. Reopen the panel from **View → Asset Library**.

In **Animation**, use **Bake in Studio** or **Bake in Blender…** to render a model’s poses. Review the views in **Billboard**, choose **Apply to this object** for a placed model and click **Save Billboard**. Edited sources prompt for review before saving older frames. See the [billboard workflow](help/27-billboards.html) for display timing, memory and Blender limits.

Use **Import assets…** for Picoware or Blender PWBB v1 billboard `.bin` files. Search **billboard** to see their thumbnails, then double-click one to place it at its authored world height. Y rotation controls the facing direction. Keep the Blender billboard metadata beside the binary to align its first view to the exported forward axis. The editor accepts a matching `.bin.json`, or `metadata.json` in a folder with one billboard. **Play** previews the file’s poses at its recorded frame rate. Saved scenes embed the frames and transparency masks.

The importer reads 40-byte triangle records, six little-endian float32 UV coordinates per triangle, and little-endian RGB565 textures of 64 × 64, 128 × 64 or 128 × 128 pixels. The desktop editor supports up to 2,048 triangles per mesh.

The layout covers PicoGTA’s 840 × 840 world (X/Z from −420 to +420). Major grid lines mark 84-unit road blocks. Search **road-flat** to place a straight, bend or hill at scale 1. A straight follows Z at 0° and X at 90°. When all four hill section files are together, importing a section also adds the complete **road-flat-hill**. Play mode follows the placed road surface and hill banks.

Use **City → Import PicoGTA models…** to select PicoGTA’s `src/assets` directory once. **Generate PicoGTA block…** adds the four bordering streets and up to 20 building lots at the given grid column and row (−5 through 4). Neighboring blocks share their border street. Building sizes and street-facing doors follow PicoGTA’s coordinate rules, and the generator leaves hill banks clear. Choose **City → Open full PicoGTA map…** to create an editable scene covering all 100 blocks. The static layout contains 220 roads and 1,719 buildings. A desktop scene holds up to 4,096 objects. Device memory depends on the assets and target.

For desktop Play, the Picoware SD player and C++ header exports, connect **Game starts → Always → Stream scenery** to load nearby City roads and lots. Use the [block walkthrough](help/07-city.html#stream) and check the estimated startup peak. The full city has no measured PicoCalc budget yet.

**Add road segment…** and **Add building lot…** place individual grid elements. Right-click one and choose **Placement** to change its address, road profile or building model. A road starts at the given intersection and runs 84 units along positive X or Z. Its dashed line on the layout map shows the path center. Ordinary library props retain free transforms. C++ exports include the authored `gridObjects` addresses and `pico_studio::sampleRoad(placement, progress, laneOffset, sample)` for querying road position, elevation and grade. Grid placements are saved in version 6 scenes.

**Display → Ground Shadows** in the 3D view toggles the scene’s daylight shadows. In flat rooms made from face-colored meshes, the editor and PicoCalc SD app project the mesh silhouettes onto the floor and other props. The SD app bakes these shadows at build time. In PicoGTA scenes, meshes cast simplified bounds-based shadows and billboards cast their sun-facing animation mask onto the ground and PicoGTA roads. The switch is saved with the scene and carried into C++ export. Enable the engine’s alpha polygon callback for blended shadows on the target display.

Asset Library, Scene Objects and Transform float over the canvas. Drag a panel by its name to move it or use its lower-right grip to resize. Drag the title to a highlighted editor edge to dock the panel or choose a side from its **Dock** menu. Drag the divider to resize a dock and choose **Return to canvas** to float it again. Each overlay also has controls to collapse, detach to a separate window, and close. A detached panel has a **Return to canvas** button. Drag a 2D or 3D viewport’s title bar to undock that view. Reopen closed panels from **View**. The layout is remembered on exit. **View → Restore Default Layout** returns all panels to their original positions.

Choose **Options → Pie Menu Editor…** to customize nine wheels for scene objects, multiple objects, Player start, city placements, empty canvas, tile brushes, empty graph space, scene nodes and object nodes. Right-click a prop and choose **Nodes** to edit it, or right-click empty space and choose **Scene Nodes**. Right-click a node header for its commands. Drag a command onto a slice, or drag two slices onto one another to swap their positions. [Customize pie menus](help/17-pie-menus.html)

The [scene ribbon](help/42-ribbon.html) groups tools by task. **Design** follows the selection. **Insert** opens the asset gallery and prefabs. **Terrain**, **City**, **Gameplay**, **View** and **Build** collect the editing, testing and packaging tools. Tile games use **Tile Map** for brushes. Choose **Ribbon** for Expanded, Compact or Collapsed mode. Use **F10** for key tips and **Search commands…** to pin favorites. Named layouts remember ribbon settings.

In each viewport, **Display** offers **Textured**, **Solid**, **Wireframe** and **Textured + Edges**. The 2D Layout also offers **Footprints**, its default. The tile painter has its own **Display** menu. Each workspace remembers its choice, and the 3D setting applies across Quad View. [Viewport shading comparison](help/18-display-modes.html)

Open [Editor Settings](help/16-appearance.html) with **Ctrl+,** and press **Ctrl+F** to find a theme, ribbon size, display option, node check, UI Designer snapping, audio chip, MIDI default or integration. **Apply** saves across projects. **Reset this page** stages just one section. Agents can inspect and preview preferences through [studio.settings](help/51-mcp.html#preferences).

Choose **View → Quad View** (Ctrl+Alt+Q) or choose **Quad View** in the view selector to show Top, Left, Front, and 3D together. Middle-drag to pan and scroll to zoom in each fixed orthographic pane. Selecting or transforming an object updates all four views. Play uses the 3D pane. Toggle Quad View again to return to the layout map and 3D view.

The 3D editor opens in an elevated **Orthographic** view of the scene. The ground grid follows world X and Z at Y = 0. It hides objects on the far side of the floor. Use the projection command under **Display** or press **Numpad 5** to switch between Orthographic and Perspective. Middle-drag to pan and **Shift + middle-drag** to orbit. **Ctrl + Shift + middle-drag** zooms. Double-click the middle button to frame the scene. Use **Move** to place **Player start** and **Rotate** to aim its gold arrow or drag the green ring in either 3D View or 2D Layout. Enter an exact heading with **Transform → Rotation Y**. Click a signed axis in the upper-right gizmo to look from that direction. **Numpad 1 / 3 / 7** select front / right / top, and **Ctrl** selects the opposite side. The navigation overlay has **Zoom In/Out** controls for the orbit pivot. **Frame Selection** fits the selected objects or player start, **Frame Scene** fits the scene and start, and **Frame World** shows the editable world bounds. These controls keep each pane’s viewing direction in Quad View. **Show Grid** toggles the 3D construction lines independently of the layout map. Camera framing and grid controls are available while editing or paused. Right-drag to look, use WASD to fly, Q/E to descend or rise, and hold Shift to move faster. Hold the left and right mouse buttons together and drag up to raise the camera or down to lower it. Roll the mouse wheel toward you to zoom in at the pointer or away to zoom out.

Right-click a prop and choose **More… → Reset transform** to clear position, rotation, scale, or all transforms. The inspector also has a **Reset** menu. **Alt+G** clears its X/Y/Z position to the scene origin, **Alt+R** clears rotation, and **Alt+S** returns each scale to 1. **All transforms** applies all three.

Use the arrow beside **Play** and choose **Play in Separate Window** (F6) to walk the current scene while keeping the main 3D editing camera available. Press Esc in the game window to finish.

Click **Play** to start at the authored player start. Click a visible object to select it, drag it or its transform handles to edit, or right-click for the object menu. These edits carry over when you stop and save the scene. Walk with WASD or Up/Down and turn with Left/Right. Play renders the engine’s scene at 320 × 320. The desktop preview depth-tests each pixel for drawing and picking, including buildings partially hidden by a hill. Like PicoGTA, it paints the sky and ground behind the scene and draws road meshes over that backdrop. Walking checks the player's clearance against transformed object footprints at the current ground height. A blocked start stays selected and the status bar names the overlapping object. **Pause** returns to the editor camera while the game waits. Closing the 3D panel during embedded Play also pauses the session. **Resume** reopens the view and continues from the player's paused position. **Stop** returns to the editing camera you had before Play. Save and reopen editable scenes as `.picoscene` files.

**Export C++** embeds the level geometry and initial camera pose in a header. For an export named `village.hpp`, include it in a game project that has Pico Game Engine on its include path. Register the returned level before starting the game.

```cpp
#include "village.hpp"

bool addVillage(Game &game) {
    Level *village = scene_village::create(game);
    if (!village) return false;
    game.level_add(village);
    return true;
}
```

With **Stream scenery**, Build Output shows active objects at spawn and total placed objects. The generated level updates around the camera during `game.update()`. See [streaming in a C++ game](help/06-files.html#stream) for collision checks, persistent IDs and restoring a saved position. Without this rule, all placements load at startup.

The game supplies its display, input and player movement. For textured scenes, deploy the exported `scene-assets/` folder to the game's storage at the same relative path. Enable the engine's textured triangle and storage callbacks. Set `ENGINE_MAX_TRIANGLES_PER_SPRITE` high enough for the largest mesh before building the engine.

Billboard C++ exports embed their RGB332 frames and masks. Enable the engine’s masked image callback (`ENGINE_LCD_BLIT_MASK`) on the target display. For animated billboards, call the generated scene namespace’s `setBillboardTime(*level, elapsedSeconds)` before rendering.
