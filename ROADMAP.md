# Pico Scene Studio roadmap

[Creative independence](#creative-independence) · [Next work](#remaining-development) · [Acceptance tests](#creative-independence-tests) · [Completed](#completed) · [Awaiting verification](#implemented-awaiting-verification) · [Future ideas](#future-ideas)

## Creative independence

**Can a creator rebuild [A Slightly Dead King](help/55-king.html) from a blank project using Studio alone?** That is the release test. A creator must be able to draw or import the art, place it visually, author the rules, preview the game, diagnose a broken puzzle and publish a playable PicoCalc package. No source edits, hand-written project files or mandatory coordinate entry. Keep the existing playable example and editable project available throughout.

**Start here** · In the first room of a blank adventure, follow [Opening, endings and hints](help/64-adventure-story.html). See the [King rebuild](#king-rebuild) for the clean archive test. Try the [three editable examples](help/65-first-adventures.html) and see [Phase 9 results](#creator-validation).

**28 December 2026** · 34 completed, 9 awaiting verification, 2 in development or planned and 3 future ideas.

Phase numbers give the delivery order. Each milestone has one permanent ID. When its status changes, move the row and keep the number. The 2D and 3D starters share ID 4. Carry forward previous evidence with its original scope. A passing test for one tool does not verify the entire editor.

<a id="picoware-game-creation-studio-roadmap"></a>
<a id="next-milestones--mcp-game-logic-and-midi"></a>
<a id="where-we-are"></a>
<a id="milestones"></a>
<a id="delivery-and-acceptance-criteria"></a>

## Remaining development

**Next priority** · Follow the [2.0.0-beta.1 release plan](RELEASE_PLAN.md) for the editor fixes, native package checks and merge criteria. The physical MIDI board test is deferred. Automated MIDI checks stay in the beta workflow.

[Beat Foundry validation](FOUNDRY_VALIDATION.md) combines milestones 28, 35 and 19. The earlier PicoCalc runs covered all 364 scripted hits. The [authoring follow-up](help/66-beat-foundry.html) connects notes and music, corrects the dashboard and Problems, and adds Continue to fresh example copies. The follow-up has editor and simulator evidence only.

The [Relay mixed route](FOUNDRY_VALIDATION.md#relay-mixed-route) passed scripted authoring checks in two layouts, export, simulator playback and a silent PicoCalc replay including failure, direct retry and Continue.

1. Run the [first-time walkthrough](tests/creator_walkthrough.md) with a new participant. Record the first wrong turn in each layout.
2. Check physical controls and audible sync. Keep the [earlier USB stall](#runtime-budgets) open until its cause is understood.

**Supporting work and existing commitments** · Keep the silent baseline for [physical audio checks](#physical-audio). The [archive portability check](#arrangements) can proceed independently on a second computer without MIDI devices.

| ID | Work | What would close it |
| --- | --- | --- |
| 35 | [PicoCalc performance and memory budgets](#runtime-budgets) | Set numerical limits and measure frame time, input polling and heap as scene and rule counts grow. |
| 28 | [Live MIDI](#live-midi) | Verify the packaged RtMidi backends on Windows and macOS. Physical input, clock changes and reconnect on all three platforms are deferred. |

## Completed

These capabilities are available in the stated environments. Device checks for newer builds are tracked separately.

| ID | Delivered | Evidence and scope |
| --- | --- | --- |
| 1 | Projects and starter games | Open an existing scene, set an entry room and build a playable [Picoware app](help/21-new-game.html). |
| 2 | Large-world loading | Desktop Play, the SD player and [C++ level exports](help/06-files.html#stream) support nearby scenery. [Desktop checks](#runtime-stress-test) cover stable IDs, picking, collision, save and return, and separate active and placed counts. |
| 3 | Interaction rules and player feedback | Key and Door passed pickup, prompt, HUD, travel and restart checks on PicoCalc. |
| 4 | 2D and 3D authoring | [Gem Trail](help/11-tile-games.html) and [Beacon Run](help/12-exploration.html) passed desktop, simulator and PicoCalc playthroughs. |
| 5 | Packaging and direct USB installation | [Package Game](help/13-packaging.html) and [USB installation](help/14-usb-install.html) put assets in a separate `.dat` file. Studio uses `.mpy` bytecode when it finds `mpy-cross` and reports a `.py` fallback otherwise. [Build Picoware App](help/09-projects.html) still exports one Python source file. |
| 6 | Canvas and workspace layout | [Project Explorer and level tabs](help/29-project-browser.html) organize rooms and their contents. [Canvas overlays](help/15-workspace.html), saved layouts and detachable views preserve camera and selection. |
| 7 | Placement and editing | Asset search, transforms, tile brushes, [Object Properties and component removal](help/46-object-properties.html#removal), [editor shortcuts](#direct-access-audit), panel toggles and [preferences](help/16-appearance.html) are available. |
| 8 | Play and Build controls | Both Play modes and packaging passed desktop checks. The [Build menu](#installation-checks) also passed installation and launch checks on PicoCalc. |
| 10 | Editor operations through MCP | The [stdio test](tests/check_mcp.py) covers project, graph, asset, Play, history and delivery operations. See the [tool mapping](#node-editor-and-mcp-progress). |
| 11 | Separate Music and Sound FX nodes | [Audio Studio](help/43-audio-studio.html) supports [direct assignment and scene saving](help/43-audio-studio.html#quick), editable arrangements, game preview, project tracks and typed clip inputs. [Gem Audio](examples/Gem%20Audio.picoscene) exercises independent triggers. |
| 12 | Desktop MIDI editing and conversion | Docked recorder, [piano roll](help/50-midi.html#resize) with pan, wheel zoom, move and resize, [MIDI files](help/50-midi.html) in formats 0, 1 and 2, track and event edits, controller lanes, MIDI export, WAV rendering and tone conversion. |
| 13 | Reusable game logic | [Construction Kit](#node-construction-kit) covers outcomes, ordered actions, typed calls, groups, breakpoints, stable IDs and graph recovery. 3D rooms support [26 object triggers](help/23-node-editor.html#trigger-library) and [Edit Code](help/23-node-editor.html#code) supports node and level overrides. |
| 15 | [MCP workflow audit](#coverage) | The desktop tests cover draft conflicts and Undo, workspace recovery, MIDI takes, and creating, testing, reopening and packaging both game types. Physical keyboard input also passed on Linux. |
| 16 | Gameplay audit fixes | [Exit Run](examples/Exit%20Run.picoscene), [Gate Patrol](examples/Gate%20Patrol.picoscene), [Key Delivery](examples/Key%20Delivery/Key%20Delivery.picoproject), [Guard Duty](examples/Guard%20Duty.picoscene) and [Target Practice](examples/Target%20Practice.picoscene) cover all six gameplay tasks. |
| 17 | Desktop chiptune previews and tracker conversion | [Chip voices](help/50-midi.html#chip) and [XM, MOD, IT and S3M conversion](help/50-midi.html#tracker) depend on the available libraries. Games play compact tones. |
| 18 | Current installation paths | [Build menu and MCP](#installation-checks) each passed a fresh install, SD verification, launch, update and relaunch on PicoCalc. |
| 20 | Exported gameplay and large scenes | Tested Sky Ferry, Timed Gate, Cloud Run and the [full streamed city](#runtime-stress-test) on PicoCalc, including collision and save recovery. |
| 23 | [Graph routing](#more-versatile-game-logic) | [Route integer result](help/49-subgraphs.html#integer) forwards typed inputs. [Reuse and trace checks](tests/check_mcp.py) passed in a second level. The [exported reward](tests/routing_sim.py) passed in the Picoware simulator with and without audio. |
| 24 | [Shared clips](help/43-audio-studio.html#shared) | Stable IDs, linked edits, independent copies, archive recovery and deduplicated room tones passed [desktop and simulator checks](#shared-clips). |
| 26 | [Playback controls](#playback-controls) | Queues, fades, markers, room continuity and effect arbitration in Play and SD games. PicoCalc ran a mixed audio sequence and restored volume on exit. |
| 27 | [MIDI editing and rendering](#conversion) | Drum grid, range edits, controller ramps, a built-in bank of 16 synthesized instrument families and expanded conversion reports. A test reduction matched the MicroPython simulator trace. |
| 29 | [Back and relaunch](help/14-usb-install.html) | Timed Gate and Cloud Run returned twice to the physical PicoCalc desktop and passed [the relaunch check](#back-check). |
| 33 | [Cutscene editor](#cutscene-editor) | The [docked timeline](help/54-cutscenes.html) supports reusable clips and editable 3D camera paths. Play [Sun Key](examples/Sun%20Key.picoscene), [Star Courier](examples/Star%20Courier.picoscene) and [Boot Tax](examples/Boot%20Tax.picoscene). The Tower check on PicoCalc covered completion and skipping. |
| 34 | [Node Editor completeness and discoverability](#node-discovery) | Add Node and Node Library cover the runtime catalog across all three game types. The editor and MCP share all 26 object triggers, 90 first actions and branch compatibility checks. |
| 36 | [Properties and workspace consistency](#workspace-checks) | Graph shortcuts open the referenced prop by ID. Desktop checks cover keyboard access, duplicate names, removal, Undo, dock state and scaled layouts. |
| 37 | [Automated gameplay comparisons](#gameplay-parity) | CTest compares desktop Play with the packaged player at 11 checkpoints. Both audio configurations and the deliberate mismatch check passed. |
| 38 | [Project migration and recovery](#project-integrity) | Desktop and MCP checks covered legacy copies, a real interrupted session, [recovery preview and ZIP restore](help/28-project-tools.html), shared clips and gameplay parity. |
| 40 | [Phase 1 · Editor consistency](#phase-1-review) | Verified the desktop workflows across blank and example projects, canvas and graph edits, draft handling and workspace customization. Device timing remains under [35](#runtime-budgets). |
| 41 | [Phase 2 · Sprites and backgrounds](#asset-creation) | [Candlelight](examples/Candlelight/Candlelight.picoproject) demonstrates painted layers, player poses, named animation, parallax, foreground occlusion and shared candles. Checked the desktop editor, Play, export and host simulation. |
| 42 | [Phase 3 · Characters and animation](#character-motion) | [Candlelight](help/59-character-motion.html) demonstrates path editing, timed dialogue, pickup, exit and return. Verified the King wax sequence in desktop Play and compiled Picoware simulator packages. Physical timing remains under [48](#creator-validation). |
| 43 | [Phase 4 · Dialogue and interactions](#dialogue-and-interactions) | [Lumen’s birthday](help/60-dialogue.html) includes a branching conversation, optional jokes, a wick and wax recipe, item use and a gift. Desktop Play and the compiled Picoware simulator passed the puzzle. Physical validation stays under [48](#creator-validation). |
| 44 | [Phase 5 · Cinematics and effects](#cinematics-and-effects) | [The royal spell and two pickups](help/61-adventure-cutscenes.html) use the shared Cutscene Editor. Desktop replay and the Picoware simulator passed. Physical playback and audible output remain under [48](#creator-validation). |
| 45 | [Phase 6 · Mixed gameplay](#mixed-runtime) | [Moon Vault](examples/MoonVault/MoonVault.picoproject) carries a key through three kinds of level and restores the changed conversation. Desktop Play, simulator and physical PicoCalc passed. |
| 46 | [Phase 7 · Game debugging](#game-debugging) | [Debug Scene](help/63-adventure-debug.html) pauses on a failed adventure condition and steps through the repaired pickup. Verified in the running editor and through MCP. |

## Implemented, awaiting verification

| ID | Check | What would close it |
| --- | --- | --- |
| 9 | First-time creator walkthrough | Observe a new creator using both starters on fresh and customized layouts. Ask them to show a message when approaching a door without naming the menu. Record the route, hesitations and prompts needed. Repeat after fixes. Include a prop, a pickup rule, a gem, Quad View, keyboard navigation, layout restore and installation. |
| 14 | Linux MIDI input, recording and playback | Both clip types passed [physical input and conversion](#keyboard). Check sustain, controllers, clock, reconnect, external playback and timing during game play. |
| 19 | Audio responsiveness on PicoCalc | Run the [speaker and timing checks](#physical-audio) and record input latency, sound, drift, frame time and heap. Compare chip previews with the relevant hardware separately. |
| 21 | Additional display profiles | Measure contrast, controls and memory on Flipper Zero and POOM with the applicable monochrome or grayscale [board profiles](help/29-project-browser.html#board). |
| 22 | File compatibility | Compare [MIDI round trips](#file-checks) with an independent reader. Check additional tracker dialects with real projects and document conversion losses. |
| 25 | Editable arrangements and longer songs | On a second computer without MIDI devices, open the [same archive](#arrangements) in the editor and through MCP. Compare both original files byte for byte and verify both edited sequences. |
| 39 | [Phase 2 · Bitmap Font Designer](help/58-bitmap-font.html) | The editor, Play and exported player code agree in host tests. On PicoCalc, check the star and outlines in Candlelight, dialogue wrapping, memory headroom and redraw while moving. |
| 47 | [Phase 8 · King rebuild](#king-rebuild) | The public editor rebuild, archive, three endings and restart passed. Record a first-time player's duration against the roughly 20-minute goal during Phase 9. |
| 48 | [Phase 9 · Creator and hardware validation](#creator-validation) | Complete the [observed walkthrough](tests/creator_walkthrough.md), extended continuous rendering and hands-on D-pad and speaker checks. Automated device runs used temporary slots. |

## Future ideas

These proposals depend on hardware, platform support or measured performance. They are outside the current delivery commitments.

| ID | Idea | Decision point |
| --- | --- | --- |
| 30 | [MPE, MIDI 2.0 and Universal MIDI Packets](#advanced-midi) | Establish compatible endpoints and verify expressive per-note input, playback and MIDI 1.0 fallback. |
| 31 | [Richer game audio](#audio-experiments) | Test rendered loops, adaptive music and overlapping effects against measured SD, input and frame budgets before considering live synthesis or spatial mixing. |
| 32 | More board profiles | Evaluate Cardputer and ADV audio individually. Revisit Flipper One and e-paper when their display and runtime details are available. |

## Creative independence tests

### Phase 1 review

**Baseline · dev `35824ca` · Linux, Qt offscreen, 1320 × 700** · In independent King project copies, Ctrl+Shift+F at 100% and **Edit → Find Project Nodes…** at 150% opened a blocking dialog. Escape returned to the unmodified project. At 150%, the existing Rule Explorer and adventure canvas were available together. The structured search `graph.list` with `project=true` and `search="Wax"` returned 18 matches. These observations cover project search only.

**First repairs · Linux, Qt offscreen** · The existing [Rule Explorer](scene/rule_explorer.hpp) and [Node Editor](scene/node_editor.cpp) now host project search. Ctrl+Shift+F, the Edit command and the graph toolbar use the same action. Ctrl+F returns to local rules. Project results use the same catalog as `graph.list` and recheck the selected room and step before opening. In a compact dock the list takes the graph’s place until a result opens.

| Workflow | Review against existing tools and evidence |
| --- | --- |
| [Project search](help/23-node-editor.html#project-search) | Compared the local explorer with the blocking picker in a King copy. Reused the outline, scoped shortcuts and item menus. At 760 × 620 and 1320 × 800, 100%, 125% and 150%, the room stayed visible. All 18 Wax results were reachable and visibly selected with F3 at the smaller size. Verified Enter, reverse cycling, Esc, Menu, Shift+F10, right-click on an unselected step and stale-result rejection. The two Royal Kitchen “Take item · Wax” results opened steps 39 and 46 on different branches. |
| Cross-room edits | At 150%, changed Banquet Hall dialogue in Tools, followed a different room’s result and verified that the draft survived. Apply made the new words searchable. Undo removed them from the results. A hidden Grid Spacing edit also survived an attempted room change. Tested `graph.list`, `project.open_level` and `graph.open_editor` with preview and invalid targets. |
| [Node inputs](help/23-node-editor.html) | Reproduced the blocking Save Group, Grid Spacing and Add Step prompts. Reused the adventure Tools tabs for these inputs and new value names. Tested saving a group, invalid names, changed selection, hiding and restoring a delay, changed grid settings, timed steps and Undo. Existing structured paths include `studio.panels`, `graph.save_group`, `graph.add_step` and `graph.update_node`. The local preset overwrite confirmation remains. |
| [Linked Properties](help/39-beacon-run.html#prefab) | Replaced the two sequential pickers with one Tools tab per prop. Project and Object Properties share the action and `prefab.update` uses the same scene operations. Checked two linked crate copies, invalid refresh, changed selection, Cancel, Make unique and Undo. The affected-props confirmation remains. |
| [Standalone King dialogue](help/55-king.html) | Reproduced two nested editors in the player. The existing player now pauses on its own dialogue page. Reused item menus and `adventure.king` validation. Checked keyboard and pointer access, two drafts, returning to play, Cancel, Apply and Undo. Project authoring continues to use the main editor. |

**Workflow review · 27 December 2026** · Used the [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html), [shortcuts](help/08-shortcuts.html) and [design conventions](AGENTS.md) as the baseline. Compared the running Rule Explorer, Tools tabs, Sprite Animator and brush previews before changing their entry points. The existing dock, action registry, scene history and target checks serve both primary commands and item shortcuts.

| Area | Entry points and checks | Result |
| --- | --- | --- |
| New Game, Examples and Project Explorer | Created and reopened 3D Scene, 2D Tile Map and Adventure presets. Inspected saved scenes and F5 and F9 frames. Compared editable example copies, converted a standalone scene and added an adventure room to other game types. Used right-click and Shift+F10 to cancel and apply a rename. Tested level duplication, protected removal, removal preview and reopening. | The 3D frame shows sky and ground. The two 2D playfields start black. No authored art, objects or story rules in the presets. New group, Rename and Move to group now use Tools and keep the original room or group identity. |
| 3D, 2D Layout, tile and adventure canvases | Used crate placement and movement in the two scene views, Gem Patrol paint and erase, and King sprite and hotspot placement. Checked canceled drops, invalid destinations, the selection outline, undo and redo. Retained camera movement, Shift+right-click for tile actors, and graph disconnect. | The tile preview now uses the shared mint, red and amber guides. Escape discards a stroke or a scene transform. A committed drag takes one Undo step. Adventure drops outside the picture now show the blocked color. |
| Node Editor, Game Flow, lists and Properties | Compared saved node layouts and rules-only scenes, followed references and distinct branches, edited ordered steps and revisited saved groups. Exercised unselected targets, Menu, Shift+F10, keyboard search and Undo. | One Rule Explorer serves both search scopes. Subgraph names, object preset options, Share Scene Rules and Save Screen Group use Tools. Saved rule replacements retain the affected-room review. |
| Sprite Animator, assets, Audio Studio, Cutscenes and UI Designer | In King, detached Sprite Animator, hid it and reopened the same named draft. Checked asset naming, shared clips, a MIDI edit against a changed song, hidden cutscene playback, key cancellation, HUD drafts and saved recovery. | Panel controls preserve field focus. The shared clip tab survives a save that reloads its room. Changed targets reject stale edits. Document switches protect pending room tools. Scene and graph recovery remain separate from temporary input fields. |
| Ribbon, panels and commands | Used F10, Ctrl+Shift+P, pinning, shortcut conflicts, group order, overflow, shared dock toggles, layout save and restore, and Ctrl+, from the main editor. | Welcome, Editor Settings, Customize ribbon and the command palette use Tools. Keyboard shortcuts open inside the Workspace settings page. Narrow settings scroll inside the active category and keep the action buttons visible. |

**Verification scope** · Linux with Qt offscreen. Repeated the King layout, keyboard, settings and Wax search sequence at 760 × 620 and 1320 × 800 at 100%, 125% and 150%. The [desktop tests](tests/studio_tests.cpp) and [King tests](tests/king_ui.cpp) cover individual editing workflows. At each higher scale the focused suites covered editor tools, settings, ribbon, dock resizing, Project Explorer, project assets, audio and King UI. The [MCP checks](tests/check_mcp.py) also cover preview, invalid input, Undo, save and reopen, shared references and simulated SD installation. See the [tool mapping](help/51-mcp.html).

**Limits** · The scale matrix covers the listed workflows. Automated Qt checks do not establish first-time creator usability, a native window manager’s behavior or physical PicoCalc timing. No physical device or MIDI port was available for this review. Project-wide mixed-engine runtime support remains tracked [separately](#mixed-runtime).

### Asset creation

#### Interactive mesh editing

**Design and review** · Compared the running Asset Editor’s transform gizmo, mesh commands and canvas panels with the [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guides. The [shape preview](help/24-asset-editor.html#shape) shares the existing mesh operations, Amount and Undo history across the ribbon, wheel and keyboard. The blank grid offers the selected primitive and Generate Asset. The [creator audit](CREATOR_AUDIT.md#asset-creation-and-model-wheel) covers the four wheel layouts and keyboard scope.

**Verification** · Ran the Qt editor offscreen, including a narrow layout and 150% scaling. Checked Inset, Extrude and Bevel, exact values, invalid input, switching tools and tabs, reopening Tools, changed selections, cancellation, Undo and Redo. Checked generator search and the built-in guide. The [MCP checks](tests/check_mcp.py) compare primitive previews with the created mesh and inspect all three new wheel contexts through [asset.edit and studio.pie](help/51-mcp.html#models).

#### Generator sliders and exact values

**Design and review** · Compared the running generator’s Inspector, batch controls and node properties with the Cutscene Editor slider and the [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guides. The [generator sliders](help/32-generator.html#sliders) reuse the recipe validation and history used by exact entries. Each panel has an inline Advanced checkbox. Changing it leaves the draft untouched.

**Verification** · Checked dragging and Undo, keyboard steps, switching generator types, reopening node properties and editing a variation limit in the running editor. Checked the narrow layout and 150% scaling. The [MCP workflow](tests/check_mcp.py) checks numeric limits, precision, valid previews and invalid values through asset.generators and asset.generate.

#### Static mesh startup memory

**Design and review** · Compared [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guidance with the running editor’s F8 report and Resource budget dock. The existing controls and MCP tools `build.budget` and `build.check` share the [memory report](help/30-compatibility.html). A room estimate uses the exporter’s partitions for small meshes. Large or heavily split meshes show an approximate count until export.

**Reproduction** · A 112-triangle tree with shadows produced 295 partitions. The PicoCalc debug log captured a failed 989-byte allocation while decompressing ground shadows on the first draw. The loader reported 130,832 bytes free just after import. That earlier figure cannot establish how much contiguous memory remained at the failed read.

**Fix and verification** · Packing the partition directory in 19 blocks initially reduced SD data from 84,469 to 70,711 bytes. Limiting batches to 12 triangles reduced the largest decoded mesh batch from 988 to 456 bytes and brought final SD data to 74,934 bytes. On allocation failure the player can release cached meshes and retry the same batch once. All 1,672 triangle records retained their order. Five simulator views matched pixel for pixel in streamed and resident modes. Under memory pressure the original export failed on the first draw. The new export passed with 116,672 bytes free after import. Collision and interaction checks passed.

**PicoCalc Pico 2 W** · At 240 MHz the first directory-only build launched through Games in 3.55 seconds. With 9 KiB of extra payload held in memory, the final temporary build launched in 3.69 seconds with 123,248 bytes free after import and 81,568 after the first draw and collection. The game stayed active for three more frames. Both temporary files were removed and the original package hashes verified. After installation, both files matched the tested package. The installed game launched through Games in 3.67 seconds and had 84,512 bytes free after the first draw and collection. Picoware restarted. Automated menu checks used an offline view manager and did not exercise physical keys.

#### Procedural Generator · Phase 3

**Design plan and review** · Compared the running generator, Sprite Animator and Game and sprites against the [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guides. The Output tab shares SceneRibbon commands, key tips, search and pins. Right-click or Shift+F10 on a generator or variation opens the exact recipe in Sprite Animator. Room and tile authors can choose a model in the same Asset Editor and return to their existing draft. The original sprite target and its Apply and Cancel checks still own the final write. No second graph editor or new modal input.

**Verification** · [Rebuild the village](tests/rebuild_village.py) with the Studio executable and a fresh destination. The script previews and generates the assets, saves a scene and streaming graph, then reopens the source archive with a clean profile and checks each source recipe before packaging. The [simulator route](tests/village_sim.py) and [opt-in device harness](tests/creator_board.py) with `--only Village` start the packaged game, collect the pass and seal, turn and exit. [MCP guide](help/51-mcp.html#generator-output).

**PicoCalc Pico 2 W** · On the connected board at 240 MHz with 320 × 320 output, the first passing scene with ten billboard instances used 41,936 data bytes. The revised village with 11 billboards and two streamed meshes used 7,045 data bytes. Both builds completed the same 13 scripted forward taps including releases. The run took 21,966 ms initially and 5,127 ms after the scene and renderer changes. The final player loaded in 2.42 seconds with 145,088 bytes free after collection. These are measurements of one scene. Per-asset detail targets are heuristic and cannot guarantee a frame rate. Temporary files were verified and removed, then Picoware restarted. Manual controls and sound were outside this automated check.

#### Procedural Generator · Phase 2

**Design plan and review** · Compared the running generator and Node Editor with the [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html) and [node](help/23-node-editor.html) guides. The catalog keeps the existing thumbnail, live preview, variation and placement workflow. The [generator document](help/32-generator.html#graph) uses the Node Editor canvas and the same sockets, navigation, context gestures and selection feedback as interaction graphs. Generator nodes use parent connections and compose meshes. The Asset Editor owns local Undo and Redo, independently of gameplay rules.

**Content** · The ten catalog categories contain 60 built-in generators. Custom graphs can use these generators, seven primitives and a Group. Settings include relative transforms, repeated copies, scatter and material assignment. Each exposed control participates in the Inspector, locks, numeric ranges and batch generation. Recipes carry the graph, node positions and visual style. The personal library uses the existing local presets. No project artwork changes just by selecting a style.

**Review checks** · [Editor tests](tests/studio_tests.cpp) exercise original recipes, minimum and maximum dimensions, seed variation, model round trips, exposed controls, node addition, removal and Undo. [MCP tests](tests/check_mcp.py) preview every catalog entry and reject cycles, recursive sources and invalid removal. The built-in guide shows a house with a child tree and a reusable placement control.

#### Procedural Generator · Phase 1

**Design plan and review** · Compared the running [Asset Editor](help/24-asset-editor.html), Asset Library and Sprite Animator with the [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guides. The old type selector occupied a crowded model panel. The [generator](help/32-generator.html) now uses the same Asset Editor and camera, shared side panels, Sprite Animator’s grouped ribbon and Asset Library renderer. The thumbnail gallery is a resizable dock. The scene and asset File menus, command search and library menu lead to this workspace. Saved models reopen through Edit Asset. Model, Texture, Animation and Billboard keep their existing gestures. Mesh edits finish generation and Undo restores the recipe.

**Scope** · Tree, Rock and Building have a shared catalog, deterministic variation modes, locks, ranges and versioned recipes. Drafts and preview batches stay in memory. Presets and saved models keep one recipe. [MCP](help/51-mcp.html#models) uses the same recipe validator, batch engine, preset storage and ribbon settings. Preview is read-only. Scene placement uses the existing scene history.

**Review checks** · [Qt tests](tests/studio_tests.cpp) cover legacy recipes, geometry, locked values, range validation, seed repeatability, type switching, presets, baking, scene placement and Undo. The offscreen drag test sends the generated payload through scene enter, move, leave and drop events. [MCP tests](tests/check_mcp.py) cover invalid input, previews, local presets and ribbon pins. The running Qt editor was checked at 1450 × 940 and 760 × 620, including 125% scaling, F10, command search and gallery toggling.

**Phase 2 review · 28 December 2026** · Compared the running [Sprite Animator](help/57-sprite-animator.html), its [workflow audit](SPRITE_WORKFLOW_AUDIT.md), [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html) and Examples picker with their implementations. The plan was to extend the existing timeline and share pixel drawing, local history behavior, recovery, dock visibility and target checks. The font and background open beside the live room, marker controls stay inline, and placement properties stay with the selected object. Examples uses the same independent project copy path as King. New Game still starts empty.

| Workflow | Review and evidence |
| --- | --- |
| [Frames and layers](help/57-sprite-animator.html#markers) | [Qt checks](tests/king_ui.cpp) cover 3D poses, range painting, layer edits, duration, onion skin, history, marker placement, frame selection and stale targets. [MCP tests](tests/check_king.py) exercise sheet input and output, transforms, timed image imports, named frames, attachment coordinates, events, shared edits, detachment and reopening. The usual clipboard commands remain on the same grid. |
| [Room art](help/56-adventure.html#layers) | Created the [Candlelight](help/52-example-games.html#candlelight) project through Studio commands starting from the empty preset. It has a painted balcony, a walking cat, three linked flames and a scrolling cloud. Checked F5, dialogue and the compiled package. The exported data test reads the room and layer records and runs the device strip compositor on a host GS8 buffer. It checks foreground pixels, offsets and glyphs. |
| [Lettering](help/58-bitmap-font.html) | The designer uses the shared pixel grid and the player’s glyph rasterizer and speech layout. One room owns the project speech font. Tested edits across save and reopen from another room, preview, invalid input, removal, local and scene history, cancellation, recovery and a changed target. Custom symbols use printable ASCII slots. |
| Layout | In the Qt offscreen editor at 100%, 125% and 150%, checked 1440 × 940 and 760 × 620, dock hiding and reopening, restored glyph edits, the narrow Glyphs, Draw and Preview tabs and background painting. At small sizes scroll to see the full native preview. |

**Verification boundary** · The host simulation runs the exported drawing code with an emulated framebuffer. A physical PicoCalc was unavailable. Milestone 39 retains that display and memory check.

### Character motion

**Phase 3 review · 28 December 2026** · Before implementation, compared Walk Area, the Sprite Animator and the Interactions graph in the running editor, their source and the [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html), [animation](help/57-sprite-animator.html) and [node](help/23-node-editor.html) guides. The resulting [Motion inspector](help/59-character-motion.html) shares the room canvas, selection feedback, clip markers, draft and Apply workflow. Character motion is an operation in the existing Interactions graph. Blank presets still open without artwork.

| Workflow | Review and evidence |
| --- | --- |
| Canvas and inspector | Assign named clips to movement, speech, pickup, expressions and custom states. Draw paths and extra walkable areas. The final point is the standing point. [Qt tests](tests/king_ui.cpp) cover direct and keyboard entry, target changes, hiding, recovery, cancellation, dragging, duplication, removal, Apply and referenced paths. Checked 760 × 620 and 1320 × 860 in the offscreen editor at 100%, 125% and 150%. |
| Authoring | [MCP](help/51-mcp.html#character-motion) uses the same room and graph validation. [Tests](tests/check_king.py) cover preview, invalid input, Undo, Redo, save and reopen, level duplication and custom states. A separate edited King copy demonstrates Pip walking to the candle, collecting wax, reacting to the King’s line and waiting for Dr Mortis to leave before changing rooms. The original game retains all three endings. |
| Playback | Compared desktop Play and the exported room records at 17 checkpoints, including repeated input during motion. The [Picoware simulator test](tests/character_motion_sim.py) ran the compiled Candlelight and King packages with the PicoCalc profile. Each sequence gave Wax once. Lumen returned to speak and the courtyard loaded after the exit. A physical PicoCalc was unavailable. |

To retain both simulator fixtures, set <code>STUDIO_MOTION_CAPTURE</code> to a fresh directory when running the king-player test. Extract each ZIP into its own folder. From that folder run Picoware’s desktop MicroPython with [the test script](tests/character_motion_sim.py), the Picoware checkout and the module name <code>Game_Candlelight</code> or <code>Game_SlightlyDeadKing</code>.

### Dialogue and interactions

Use the shared [Node Editor](help/23-node-editor.html) for choices, conditions, remembered conversations, optional responses, repeat visits and fallbacks. Select speakers by stable reference even when labels match. Preview portraits, expressions, speech position, font, colour and wrapping over the scene. Keep searchable dialogue history and translation-ready text separate from speaker identity.

Author Look, Examine, Talk, Take, Use, Give and a custom verb. Combine two inventory items, use one on an object and give another to an NPC. Test a failed attempt, a successful pickup, the already-taken branch and a nonessential scenery joke. Check state after leaving, saving and returning.

**Phase 4 review · 28 December 2026** · Compared the running Interactions graph and Bitmap Font Designer with the [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html) and [node guide](help/23-node-editor.html). The plan was to keep one graph, use the existing Tools shelf for a working copy and share the font preview with Play. The delivered [walkthrough](help/60-dialogue.html) follows those controls.

| Workflow | Review and evidence |
| --- | --- |
| Authoring | The room list, Project Explorer and graph open the targeted dialogue. Edit individual pages, link a reply and preview the current pose, portrait, position, colour and wrapping. Checked narrow layouts, hidden drafts, cancellation, stale targets and a second page in [Qt](tests/king_ui.cpp). |
| Script and history | [MCP](help/51-mcp.html#dialogue) and the graph use the same branch validation. [Tests](tests/check_king.py) cover identical speaker names, renaming, invalid references, a cycle, preview, removal and Undo. Page keys stay separate from speaker slots. Desktop Play searches the last 32 lines. The device Journal browses them. Saves carry choice flags. |
| Puzzle | Compared 11 desktop and exported checkpoints. Ran [dialogue_sim.py](tests/dialogue_sim.py) in the extracted Candlelight package using the same Picoware simulator arguments as Phase 3. Verified the optional Cloud joke, refusal, repeated pickup, combination, use, gift, fallback, Landing save, load and return. All three King endings still pass the desktop replay. |

### Cinematics and effects

**Phase 5 review · 28 December 2026** · Compared the running [3D timeline](help/54-cutscenes.html) with the [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guides. The plan was to reuse its dock, ruler, clip gestures and draft lifecycle. The [adventure timeline](help/61-adventure-cutscenes.html) shares those controls and uses room actions as triggers. The action owns the inventory change. The sequence only presents the result.

| Check | Evidence |
| --- | --- |
| Authoring | Scrubbed the spell in the running editor, checked F10, narrow and wide layouts at 100% and 150%, switched to Node Editor and returned to a paused draft. [Qt checks](tests/king_ui.cpp) cover keyboard insertion, removing a cue, shared references, Undo, Redo, Cancel, a stale target and Apply. |
| Timing and state | [MCP](help/51-mcp.html#cinematics) and desktop Play agree on the sprite swap, shake, flash, particles and chime at 1080 ms. [Replay checks](tests/check_king.py) cover invalid cues, preview, Undo, skipping, history, movement and changing rooms. Duplicated rooms keep reusable rewards and omit the royal opening. |
| Packaging | Checked both archives. Ran [cinematic_sim.py](tests/cinematic_sim.py) in the extracted compiled King package with the Phase 3 Picoware simulator setup. Verified the transformation, interrupted wax pickup, complete ticket pickup and inventory access. Counted three sound requests using a silent sink. No physical run was performed for Phase 5. |

### Mixed runtime

**Phase 6 review · 28 December 2026** · Compared [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html) and [Game Flow](help/34-game-flow.html) help with the running Node Editor. The plan was to extend its Level inspector, Main Menu button list, Undo history and Save Flow draft. The result uses those controls and the existing graph gestures. The [illustrated route](help/62-mixed-gameplay.html) covers authoring and play.

| Area | Result |
| --- | --- |
| Authoring | Created a Moon Vault copy, checked the inspector at 100% and 150% including a narrow window, framed the graph, selected progress, undid the edit and saved a changed checkpoint. Verified menu cancellation and keyboard history. The [MCP guide](help/51-mcp.html) maps the same IDs to flow.inspect, flow.edit, flow.check and flow.save. Reopened the archive in an isolated profile. |
| Ownership | Each Level imports named progress from the last different, completed level. Adventure visits remember story flags and inventory. Explicit imports replace both presence and absence. Counters, item quantities and tracked quests transfer between tile and 3D levels. Actors, dialogue, timers, animation, cutscenes, audio playback, HUD and signals restart with the level. Project input settings persist. [Checkpoint identity](scene/flow_progress.hpp) covers the project, route and progress definitions. Node placement can change without losing the save. Continue follows its wire when the slot is missing or incompatible. |
| Desktop | [check_king.py](tests/check_king.py) plays two laps with project reopens. Lumen gives Key, the 3D door consumes it and sets flag_open, two maze stars set flag_lit and Lumen offers Report back. Checked fresh starts, moving nodes, rejected imports and a tile-first export. |
| Export | The SD module switches engine callbacks and releases outgoing room data. [mixed_sim.py](tests/mixed_sim.py) ran the compiled package on the Picoware simulator with a 1 MiB heap and on PicoCalc. Three laps each included stop, start and Continue at all three destinations on the first lap. Checks cover state, score, changed dialogue and release of inactive renderers. |
| Hardware | PicoCalc Pico 2 W, MicroPython 1.30.0-preview, 240 MHz, 320 × 320 HEAP display. The first dungeon exhausted allocation space decoding a batch. Removing a decorative rock and baked shadows and facing the door toward the player reduced the scene from 184 to 82 partition nodes. After collection the final run had 216,480 bytes free before import, 92,432 at the menu, at least 69,984 at dungeon entry and 87,296 at maze entry. Each return to Lumen left 43,408 bytes free. |
| Timing and scope | Physical input-to-return including checkpoint writes took 1,635–1,653 ms entering Dungeon, 1,567–1,581 ms entering Maze and 1,469–1,477 ms returning to Lumen. Scripted key events exercised the real display and SD storage. This measures transitions, separate from sustained frame rates, manual keyboard feel and audio. Verified hashes and removal of the temporary app and saves, then restarted Picoware. No firmware update was performed. |

### Game debugging

**Phase 7 review · 28 December 2026** · Compared the running [Play Inspector](help/05-play.html#inspector), [Interactions canvas](help/23-node-editor.html) and [scene debugger](help/37-game-mechanics.html#debug) with the [workspace](help/15-workspace.html) and [ribbon](help/42-ribbon.html) guides. The plan was to reuse F7, the inspector dock, graph badges and history, and the Play Room renderer. The adventure inspector now uses those entry points. F5 and F9 retain their existing jobs.

| Area | Result |
| --- | --- |
| [Candle test](help/63-adventure-debug.html) | In a King copy, changed Require absent to Require on wax. At node 4 the actual flag was off. The failed condition hid Take some wax. Reversed the edit, replayed and saw the wax flag, Wax item and pickup pose. Preserving the selected value when reversing a requirement keeps the exact ID. |
| Desktop | Tested the running Qt editor offscreen, including 150% scaling and an 810 × 650 window. Used F7, badge clicks, hide and reopen, Stop, project Undo, and Shift+F10 on an earlier history entry to locate its node. Green shows the last step. Red marks the armed breakpoint. The dock scrolls at small heights. |
| State and isolation | The [desktop probe](scene/king_debug.py) uses the adventure Game class with an empty slot and no disk save or load. Test seeds apply only to the new run. Hiding restores the editable room and suspends the clock. Editing or switching rooms discards the old run. Use the room tab and start again for a different room’s graph. |
| [MCP](help/51-mcp.html#adventure-debug) | [check_debug](tests/check_king.py) exercises exact node starts, seed preview, failed and successful guards, step, resume, delayed effects, invalid input, stale revision, room changes, Undo and saved file comparisons. Also inspected a fresh blank room and stopped on Candlelight’s walk cue before the pickup. Desktop diagnostics add no debugger to SD games. |

### King rebuild

**Phase 8 review · 28 December 2026** · Compared [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html), [room editing](help/56-adventure.html) and the original King's running room list. Blank Start lacked its story section. Reused the list, Tools dock, Apply, Cancel, Undo, Shift+F10, Explorer search and existing canvas, sprite, font, node and cutscene editors. [Opening and endings](help/64-adventure-story.html) has two tabs. The F1 shortcut focused a hidden search box in Adventure. Enabled the same Help dock used by other workspaces.

| Blocker and owner | Repair and repeat check |
| --- | --- |
| 1 and 4 · Only the example could start a story | Added Set up story, three ordered ending routes, bonus line, credits, hint pair creation and removal. Ran three independent flag outcomes with only text in Gate. Verified the new preset stays black. Undo, Redo, Cancel, changed targets, hiding and resuming a draft, keyboard access, direct entry editing, 760 × 620, minimum and wide layouts at 100%, 125% and 150% were exercised across the desktop checks. |
| 2 and 3 · No public way to supply the cast and inventory artwork | Chose Classic court in the story tool. Imported 76 size-checked PNGs, then eight separate backgrounds. Invalid kit and preview left no files. The kit is a fixed format with cast, inventory order, illustrated panel, reward triggers and room effects. It retains the court choreography and fallback lines. All 18 pages have editable expressions. Tested a changed face through Apply, reopen and Undo. |
| 4 and 5 · Opening spell, puzzle outcomes and story text | [Rebuild script](tests/rebuild_king.py) reads the [reference](examples/King/King.picoproject) through Studio. Creates a fresh adventure, places the cast and hotspots, adds conditions, item transfers, travel and final outcomes via graph commands, applies lettering and binds the spell and pocket reward. Compared 459 nodes, 239 dialogue entries, all room fields and opening reactions. No manifest or scene file was written by the script. Replayed all endings from an extracted archive with a new profile and a different project ID. The first 3,256,248 bytes of packaged records and rendered art through the last fixed asset matched the original. |
| 6 and 7 · Replays had no working save slot | [MCP](help/51-mcp.html#adventure-story) now uses one temporary slot per play call. Replayed save, movement, load and isolation. [Picoware simulator](tests/rebuild_sim.py) ran the compiled package with a 1 MiB heap. All three routes traversed all eight rooms. Sampled drawing on room changes, the spell and finales. Button handling saved the wax and Continue restored room 0 at (25, 215) after a full app restart. An earlier continuous drawing run was interrupted. Full-session performance and physical controls belong to Phase 9. |

**Timing** · The [walkthrough](tests/king_route.py) already knows the solutions. Restoration took 1,384 inputs, trousers 1,383 and Keith 1,399. Scripted simulator replay with sampled drawing took 5.12, 5.18 and 5.36 seconds respectively. The restoration path showed 144 dialogue pages with 1,038 words and 1,096 walking steps. At 160 words per minute and 120 ms per step, reading and walking alone would take about 8 minutes 40 seconds. Menu use, exploration and solving time remain unmeasured. Keep the 20-minute first-play target open for an uncoached player.

### Creator validation

**28 December 2026 · Studio 2.0.0-beta.1 on dev, working tree based on 35824ca** · [First adventure projects](help/65-first-adventures.html) covers Candlelight, Moon Vault and [King Rebuilt](examples/KingRebuilt/KingRebuilt.picoproject). The [walkthrough card and observation sheet](tests/creator_walkthrough.md) separate unaided tasks from the observer’s instructions. No new creator or first-time player was observed.

**Editor review** · Compared [workspace](help/15-workspace.html), [ribbon](help/42-ribbon.html), [New Game](help/21-new-game.html), [story](help/64-adventure-story.html) and [recovery](help/28-project-tools.html) with the running Examples, Welcome and Archive Project commands and their source. Reused the Tools tabs, example selector, copy validation, F9 player and the existing archive writer. The original King remains available. The three presets stayed empty. No new workspace, gesture or editor window. The existing game player still blocks editing until closed.

- The three buttons clipped in a narrow dock. New Game and Examples now stack them when needed, as in editor settings. Checked a wide window, 760 × 620 and minimum width at 100%, 125% and 150%. Exercised command search, keyboard selection, F10, duplicate names, switching, hiding, reopening, cancellation, Create Copy and Create and Play. Returning to the draft kept its name. F1 found the offline tutorial.
- [MCP](help/51-mcp.html#levels) and the UI create independent copies. The [example tour](examples/play_examples.py) initially assumed every other project had 3D rules. It now plays all eight rebuilt rooms by identity and checks the spell. [Release checks](tests/creator_release.py) opened each archive in a clean profile and produced compiled packages. Replayed all three endings and matched 3,256,248 bytes of reference room data and rendered artwork.
- [Migration](tests/check_mcp.py) upgraded a legacy Gem Audio project to a separate shared-asset copy and left the source byte-identical. An interrupted adventure saved as a standalone room lacked the ownership record needed to play inside the game. [Archive Project](help/28-project-tools.html#adventure) can now include the recovered room without replacing its source. [A real timed snapshot](tests/creator_recovery.py) survived process termination at 60.6 seconds. Rejected stale requests, replacement projects and rooms, and existing ZIPs. Reopened and played the recovered hint. In the editor, cancelled and retried a King recovery from a test snapshot. Only the recovered scene differed among 93 archive entries. The hint appeared in the extracted game. Older snapshots without an owner ID still support individual scene recovery.

**Picoware simulator** · Desktop MicroPython from the Picoware checkout at 309ded38, 1 MiB heap, offline with silent audio. [King](tests/rebuild_sim.py) ran the 1,384, 1,383 and 1,399 input routes through all eight rooms, sampling draws on room changes, the spell and finales. Continue restored the wax at (25, 215) after restart. [Moon Vault](tests/mixed_sim.py) passed three laps through adventure, dungeon and maze with first-lap checkpoint reloads. These timings do not estimate human play time.

**Physical PicoCalc** · Pico 2 W RP2350, board 3, MicroPython 1.30.0-preview 68993f3eeb-dirty dated 26 December 2026, 240 MHz, 320 × 320, LCD mode 1 (heap) before and after load. The [USB harness](tests/creator_board.py) verified both payloads by SHA-256 in unique temporary slots. The test clock covers SD import and view startup. Heap values are bytes after collection.

| Package | Player and data SHA-256 prefixes | Load | Free before / after | Automated result |
| --- | --- | --- | --- | --- |
| King Rebuilt | 471c3bdd58c9 / 25ebbcafcb6f | 1.788 s | 216,928 / 47,920 | All three endings through credits with sampled frames. Free after each route was 63,616 / 63,584 / 65,568. Continue restored the wax, location and flags. |
| Moon Vault | 24412e72462c / 17a8c8550731 | 3.213 s | 216,352 / 91,584 | Three laps, three checkpoint reloads, correct key consumption and return flags. Entry calls took 1,277–1,657 ms. Lowest sampled free heap was 42,976. |

[Injected buttons](tests/creator_inputs.py) passed a tap, first step, held repeat after 45 ms, reversal and release. In the Throne Room, 60 tick-and-draw calls averaged 143.1 ms, with 207.7 ms at the 95th percentile and 222.7 ms maximum. The 60 alternating direction presses averaged 181.8 ms to return from the game call, with 211.6 ms at the 95th percentile and 261.7 ms maximum. These exceed the 120 ms animation interval. They exclude physical key scanning and panel response. The audio object and spell chime request were present. Audible output remains unverified.

Continuous King replay was interrupted twice. The short run reused the same temporary slot after checking both file hashes. Verified removal of both test games and test saves. Picoware restarted to an update notice. No update, permanent installation or existing save change. Back up the installed game and preserve saves before any separately authorized replacement.

**Repeat** · With mpy-cross available, run `python3 tests/creator_release.py build/pico-scene-studio build/CreatorCheck` using an empty output folder. Run `python3 tests/creator_recovery.py build/pico-scene-studio` for the one-minute interruption test. Physical testing is separate and opt-in. See `tests/creator_board.py --help` for board identification and temporary SD access.

### Definition of done for every phase

- [ ] Before implementation, compare the closest running tool, source and help. Record which workspace, commands, gestures and draft behavior will be reused. Review that comparison after implementation.
- [ ] Verify discoverability, visual placement, selection, drag feedback, keyboard access and direct item editing from primary and secondary entry points.
- [ ] Test creation, editing, duplication and removal where applicable. Check shared sources, dependencies, invalid targets, Cancel, Apply, Undo, Redo and save/reopen.
- [ ] Switch tools, hide and reopen docks, restore focus and recover drafts. Check the minimum supported width, 760 × 620 and a wide layout at 100%, 125% and 150% scaling.
- [ ] Ship structured MCP operations with the same validation, preview and state changes. Verify the task through both interfaces and keep device writes explicit.
- [ ] Update offline help, screenshots and examples. Verify older projects and compare desktop Play, packaged simulation and relevant hardware. Record pending checks instead of claiming untested results.

## Reference and test procedures

### Node Editor navigation and layout

Studio already has a minimap, branch history, a focused view and Arrange. In the shared [Node Editor](help/23-node-editor.html#explorer), Ctrl+F searches the current graph. F3 and Shift+F3 center successive results. The [project search and layout controls](help/23-node-editor.html#project-search) extend that workflow.

| Implemented control | Design reference | How to test it |
| --- | --- | --- |
| Find Project Nodes… | [Unreal Blueprints](https://dev.epicgames.com/documentation/en-us/unreal-engine/blueprint-editor-cheat-sheet-in-unreal-engine) separates local and project search. Show the room, interaction and operation for each match. | Search for Wax in King. Distinguish giving, requiring and consuming the item. Opening a result must respect unsaved work. |
| Select Upstream and Select Downstream | [Blender](https://docs.blender.org/manual/en/latest/interface/controls/nodes/selecting.html) expands selection in either direction. A designer could trace what unlocks a reward or what a condition controls. | Select a condition in a branching rule. Highlight only the requested direction, handle shared inputs once and keep wires intact. |
| Snap Nodes and Grid Spacing… | [Godot GraphEdit](https://docs.godotengine.org/en/stable/classes/class_graphedit.html) offers adjustable snap spacing. Keep free dragging available. | Move a group, preserve spacing and undo the move. Toggling snapping alone must leave saved layouts untouched. |

---

[Editor](#editor-evidence) · [MCP](#coverage) · [Audio and MIDI](#audio) · [Runtime](#runtime-stress-test)

The sections below explain how to reproduce checks and interpret results. Update the status tables above when work changes.

<a id="node-discovery"></a>

<details>
<summary>Milestone 34 · Find and use every eligible node</summary>

**Desktop results · 26 December 2026** · The [editor](tests/studio_tests.cpp) and [MCP](tests/check_mcp.py) checks compare triggers, conditions and actions by ID. The counts are 30 / 18 / 96 in rooms, 22 / 17 / 62 in tile games and 28 / 17 / 48 in arenas. The 26 prop triggers are choices under one room operation. All 90 eligible first actions appear in Add Trigger and pass MCP preview. In Beacon Run, desktop Play recorded one Welcome message per entry over two crossings of the 300 cm boundary. A fresh MCP process reopened the saved project with identical rules, node IDs, layout and prop references. First-time creator observation remains in milestone 9.

1. For 3D rooms, tile games and arenas, list the runtime triggers, conditions and actions. Compare their IDs with the shared catalog, Add Node, Node Library search, context menus, compatible wire choices, outcome pickers and MCP. Record why a choice is unavailable in a given scene or on a given socket.
2. In Beacon Run, find **Player enters range** through [Scene rules](help/23-node-editor.html#trigger-library), [Object Nodes](help/23-node-editor.html#triggers) and [Object Properties](help/46-object-properties.html#object-triggers). Cancel once, then add a message at 300 cm. Cross the boundary twice. Expect one message per entry and an unchanged door interaction.
3. Check all 26 [object trigger definitions](scene/prop_trigger.hpp) against the choices for an eligible prop. Repeat with no selection and two identically named props. Compare [MCP previews](help/51-mcp.html#object-triggers), invalid targets, Apply and Undo with the editor. Save and reopen the graph.

**Pass when** every eligible operation is reachable by name, incompatible connections are excluded, and both interfaces produce the same branches and object IDs. Keep the [trigger behavior tests](tests/check_prop_triggers.py) separate from the checks that a creator can find the controls.

</details>

<a id="workspace-checks"></a>

<details>
<summary>Milestone 36 · Properties and workspace consistency</summary>

**Desktop results · 26 December 2026** · Linux Release build with Qt offscreen at 100% and 125%. The ribbon checks span 665 to 1540 logical pixels in width, including F10, overflow, pins and restored layouts. The editor checks cover selecting a different prop, distinguishing duplicate names by number, cancelling, applying, undoing and reopening a hidden cutscene draft. MCP checks cover the referenced object IDs, stale revisions, invalid targets, removal preview and Undo.

1. Start with one prop selected. Open another prop from Scene Objects, Project Explorer, the graph and Properties using right-click and Menu or Shift+F10 where available. Confirm the exact item and level. Check the [canvas exceptions](#direct-access-audit).
2. Cancel a change, then apply it and undo it. Review dependent actions before removing a branch. Verify the other prop, shared sources and unrelated rules remain unchanged. Repeat through [MCP](#node-editor-and-mcp-progress), including a stale revision and an invalid target.
3. At minimum and wide window sizes, repeat at 100% and 125% scaling. Use F10 to reach commands, including overflow. Check pinned shortcuts, active panel indicators, shared dock tab switching and layout restore. Hide and reopen a cutscene draft.

**Pass when** every applicable command remains reachable, selection and draft ownership stay correct, and cancellation leaves scene data unchanged. Record the window size and scaling for each failure.

</details>

<a id="gameplay-parity"></a>

<details>
<summary>Milestone 37 · Automated comparisons across players</summary>

**28 December 2026** · [Desktop Play](tests/gameplay_replay.hpp) exports a two-room game, sends real key events to Preview with a scripted frame interval and records the debugger's ordered actions. The [simulator](tests/replay_sim.py) receives the same buttons and delays, runs the packaged player and records its own actions after condition evaluation. The [comparison](tests/check_parity.py) checks action order and values, messages, room IDs, inventory quantities, counters and the active cutscene after each input. A recording speaker verifies the requested tone separately from the silent run.

**Result** · All 11 snapshots matched in both modes. Two simultaneous contacts fired once each. The door denied entry, a timer fired at 100 ms, loading a save restored one pass after acquiring a second, and entering the tower and skipping the camera sequence fired completion once. A deliberate mismatch failed at input 2, Center at 20 ms, event 1. The same test also exports and runs [routing](tests/routing_sim.py), [shared audio](tests/shared_audio_sim.py) and [delivery](tests/mcp_delivery_sim.py) in disposable directories.

**Repeat** · Use the normal Studio build dependencies and a Picoware checkout with its desktop MicroPython simulator built. Studio uses compatible `mpy-cross` when available. The tested run used compiled SD packages. The defaults look for a sibling Picoware checkout and its `builds/MicroPython/desktop/micropython` executable. Override the latter with `-DPICOWARE_SIMULATOR=/absolute/path/to/micropython` when needed.

```sh
cmake -S . -B build -DBUILD_TESTING=ON -DPICOWARE_ROOT=/absolute/path/to/Picoware
cmake --build build --target pico-scene-studio world-tests
ctest --test-dir build -R '^gameplay-parity$' --output-on-failure
```

A missing simulator exits with 77 and CTest reports a skip. A failed export, a broken simulator or a state difference fails the test. For the negative control run `python3 tests/check_parity.py build/pico-scene-studio build/world-tests ../Picoware --inject-mismatch` and expect a nonzero exit with the differing event. Physical rendering and audio latency are measured separately in [the hardware workload](#runtime-budgets).

</details>

<a id="project-integrity"></a>

<details>
<summary>Milestone 38 · Project migration and recovery</summary>

1. Keep fixtures for a rules-only scene, a saved graph layout and an older multi-room project with shared clips. Open a copy, edit, save, archive and reopen in a fresh workspace through the editor and MCP.
2. Check room paths, object and node identities, wire order, node overrides, level definitions, shared clip links and independent copies. Compare gameplay before and after migration. Check that the second save preserves the migrated identities.
3. Exercise an interrupted save, a stale recovery snapshot and a damaged archive. Preview recovery, cancel, then recover a valid snapshot to a new path.

**Verified on 28 December 2026** · The [three-room fixture](tests/fixtures/legacy-project/Legacy.picoproject) kept its original checksums, room paths, object and node IDs, wiring, local overrides and level definitions. Each fixture room survived two saves and a clean ZIP restore. A prop without an ID acquired the same identity on each read. Linked audio stayed linked. In a separate two-room adventure, the shared sprite followed its source edit and the detached prop kept its own frames. Both King examples restored all eight rooms. [Gameplay replay](tests/gameplay_replay.hpp) compared the same 11 checkpoints before and after upgrading and in the exported player on the desktop simulator.

The [Qt checks](tests/studio_tests.cpp) interrupted a staged save, hid and reopened the dock, cancelled a preview and rejected a changed source at 125% scaling. The [MCP checks](tests/check_integrity.py) rejected damaged, incomplete and stale copies without replacing the active document. The [process interruption test](tests/creator_recovery.py) stopped Studio after the one-minute snapshot, recovered an adventure, saved separately and played its changed hint from the restored archive. Older ZIPs lack a full inventory. Keep [second-computer MIDI portability](#arrangements) under milestone 25.

```sh
QT_QPA_PLATFORM=offscreen ctest --test-dir build -R '^(recovery-ui|project-integrity|project-assets|gameplay-parity)$' --output-on-failure
python3 tests/creator_recovery.py build/pico-scene-studio
```

</details>

<a id="editor-evidence"></a>
<a id="editor-settings-audit"></a>
<a id="direct-access-audit"></a>
<a id="milestones-69--a-calmer-editor"></a>
<a id="player-feedback-in-milestone-3"></a>
<a id="keep-the-workflow-short"></a>

<details>
<summary>Editor evidence, settings and shortcut checks</summary>

**Desktop and physical evidence**

The [first game walkthrough](help/40-studio-workflows.html#tour) covers the common editor tasks. Use [the design rules](AGENTS.md) when adding commands. Each editor feature needs a working example, offline help and a structured MCP operation.

On a fresh layout at 1280 × 720, Beacon Run’s 3D canvas grew from 422 × 490 to 1077 × 611 at the same camera framing. With Scene Objects, Asset Library and Transform now floating over the canvas, Beacon Run uses the full 1280 × 611 viewport even with all three panels open. Gem Trail opens directly in a 1280 × 630 tile painter. Desktop checks covered selection and camera retention across all four layouts, detaching a view, restoring a saved layout, editing a prop from its overlay, brush and object pies, undo, both Play modes and ZIP packaging.

Earlier hardware runs used PicoCalc with Pico 2 W and Picoware MicroPython. The one-room project passed walking, turning, collision, exit and relaunch with scripted input. Key and Door passed locked-door, pickup, inventory, travel, exit and relaunch checks. Gem Trail passed a four-gem playthrough and restart. Beacon Run passed key, door, exit and restart checks. Both packaged starters ran on clean simulated cards. Packaged Beacon Run also passed physical installation, completion, restart and relaunch.

<a id="installation-checks"></a>

**Milestone 18 · Installation and updates on PicoCalc · 25 December 2026**

Studio [a8c14fb](https://github.com/pico-game-engine/pico-scene-studio/commit/a8c14fb79f236c1bbef07e40361f322d3a817ca3) installed two temporary tile games on a physical PicoCalc with Pico 2 W running Picoware MicroPython 1.30.0-preview in **Heap** mode. Each update changed the title and added a fifth gem. Studio verified both the `.mpy` player and the `.dat` assets on SD before each launch.

| Path | Replacement check | Captured title screens |
| --- | --- | --- |
| **Build → Install on PicoCalc…** and [**Test Installed Game…**](help/30-compatibility.html) via offscreen Qt automation | **Cancel** was the default. Both SD checksums still matched v1 after cancellation. **Replace** installed v2. | `Build menu v1` → `Build menu v2` |
| MCP `build.install` and `build.play` | The first update returned the installed v1 digest. Approving that exact digest allowed the update. | `MCP v1` → `MCP v2` |

All four launches used `wait:250` to capture the title screen. A separate SD read confirmed both v2 file pairs matched the build hashes. After cleanup and reboot, no test files remained and the original [PicoTennis](#picotennis-install) checksum was unchanged.

<a id="picotennis-install"></a>

**PicoTennis on PicoCalc · 25 December 2026**

Studio [a8c14fb](https://github.com/pico-game-engine/pico-scene-studio/commit/a8c14fb79f236c1bbef07e40361f322d3a817ca3) installed the [PicoTennis example](examples/PicoTennis/PicoTennis.picoproject) under a separate test name through `build.install`. Studio verified the 44,992-byte player and 188,548-byte data file on the SD card. The Pico 2 W ran Picoware MicroPython 1.30.0-preview with LCD mode set to **Heap** throughout.

| One run per build | Launch via AppLoader | Free heap on first court | Longest game call during held Right |
| --- | ---: | ---: | ---: |
| Previous single-file Python build | 4,076 ms | 40,928 bytes | 107 ms |
| Precompiled player and separate SD data | 2,317 ms | 72,736 bytes | 104 ms |

Both runs used `center center center right:1100` and reached the far-right lane at the serve prompt. [Device Play](help/30-compatibility.html) captured the compiled game on the first court. These timings cover scripted input. Physical key latency, speaker quality and long-loop drift remain open under milestone 19. The test files were removed and the original game's checksum was unchanged.

**Player feedback check**

1. Select the key and add a pickup rule. Choose **Show message** and enter “Picked up the brass key.” The message appears briefly while the player keeps moving.
2. In the project HUD, add an **Item indicator**, choose **Brass Key** and pick a screen corner. It appears while the player holds the item and updates automatically when inventory changes.
3. Select the door and give it an **Interact** prompt. Approaching the door shows the bound button and the word “Open”. Walking away clears it. Trying the door without the key displays “Find the brass key.” With the key, the door opens into the next room.

Use the same screen-space HUD in 2D and 3D. Preview the prompt, message and item indicator together at PicoCalc resolution so the creator can check readability. The illustrated offline walkthrough is available under “Author events, interaction prompts and the inventory HUD”.

**Editor settings**

| Scope | Where the choice belongs |
| --- | --- |
| Personal defaults across projects | [Editor Settings](help/16-appearance.html) and `studio.settings` cover appearance, workspace, display, node updates, reference checks, HUD snapping, separate Music and Sound FX preview chips, edit audition, MIDI grid and velocity, monitoring and chord conversion. |
| Workspace customization | Ribbon groups, pins, shortcuts and pie menus keep their dedicated editors. Changing ribbon size preserves the arrangement. |
| Game and clip content | Rules, node targets, track assignments, tracker ranges, conversion timing and individual clip edits stay in their respective editors. A preference change leaves scene data intact. |
| Hardware and access | Studio remembers the chosen MIDI input locally and falls back to on-screen keys while it is missing. External outputs and live MCP sessions require explicit selection. Learn mappings stay per input. Blender and graphics card selection stay local. Settings reports tracker availability and MCP launch mode. |

**Direct access audit**

The [design rule](AGENTS.md) applies to every new editor and item type. Recheck these routes whenever the destination changes.

| Starting point | Shortcut or exception |
| --- | --- |
| Scene rules and Rule Explorer | Right-click the target to edit its exact clip, HUD, panel, timeline, patrol, route, states, box or function. Input sockets keep disconnect. |
| Object nodes, Scene Objects and Game Flow | Use the corresponding event, properties, node or flow action. Preserve existing canvas navigation. |
| Room list, Project Assets and Game Flow scene list | Open the chosen scene, asset or source. MIDI and tracker sources offer explicit Music and Sound FX choices. |
| Node Library clip rows | Open Audio Studio for the chosen Music or Sound FX clip without inserting it. |
| Track Library, MIDI events and Problems | Open the track, edit the event or go to the affected item. |
| Tile map, piano roll and Sound FX curve | Right-drag remains erase. Keep brush selection and nearby editing controls visible. |

</details>

<a id="cutscene-editor"></a>

<details>
<summary>Milestone 33 · Cutscene editor</summary>

Open the [cutscene tutorial](help/54-cutscenes.html). All three examples start the sequence on level entry and count the completion signal. The 3D camera follows a rising key. The 2D camera pans from the last collectible to the courier. Boot Tax alternates wide shots with dialogue close-ups before handing the camera back to the third-person rig. Previewing and cancelling use a private copy. Apply commits a single graph edit. [MCP](help/51-mcp.html) exposes the same timed frames on the Play cutscene node.

**Tower check** · Scripted PicoCalc runs reached the same final key height (1.9) and counted one completion on normal playback, skip before the 750 ms bell and skip after it. Only the early skip suppressed the sound cue. Sun Key and Star Courier reached their goals in the MicroPython simulator and on the PicoCalc. Scripted hardware runs reached “The forest wakes!” and collected all three stars respectively. Each counted one completion and passed two Back checks with a relaunch.

**Boot Tax on PicoCalc** · The scripted SD run logged all four lines in order, returned to the follow camera, fired one completion and finished at the camp box with “Two boots lighter!” The 126 measured calls averaged 146 ms and peaked at 287 ms. Back took 297 ms on both launches. The simulator also reached the same ending with the row-sized terrain fallback enabled. A separate [terrain test](tests/check_terrain.py) forces a full mesh allocation failure and checks row order and face colors.

</details>

<a id="node-construction-kit"></a>
<a id="p1-editor-and-runtime-follow-up"></a>
<a id="p2-gameplay-construction-audit"></a>
<a id="node-presets-and-runtime-work-for-later"></a>
<a id="playable-examples"></a>

<details>
<summary>Construction Kit regression checks and examples</summary>

**Construction Kit**

The [Locked Chest project](examples/Locked%20Chest/Locked%20Chest.picoproject) exercises object outcomes and screen audio. See [the editor walkthrough](help/23-node-editor.html#outcomes) and [the tool mapping](help/51-mcp.html#construction).

| Workflow | Regression check |
| --- | --- |
| Block clearing referenced events. Copy owned branches and callbacks with the event. | Preview, paste, Undo and inspect the target ID. |
| Search the active game’s vocabulary with groups and clips. Suggest compatible blocks at wire ends. | Find Play sound directly and drag a connection to empty space. |
| Route Attempt, Success, Denied and Contact in 3D rooms. Edit linked behavior in Scene rules. | Try the chest with and without the key. |
| Chain Music, Sound FX and Stop Music in Game Flow. | Start the example from the menu and follow the choice into the level. |
| Add Step extends action sequences and Else branches with optional timers. Save and configure object groups. | Extend a branch without repeating a chance or Do Once test. |
| Follow the last execution through the prop and rule views. | Inspect the recent events, breakpoint and live values in Play. |
| Expand Graph, Minimap and node notes. | Recenter a zoomed graph and reopen a saved note. |

Construction Kit cleanup now shares block defaults, placement, group insertion, duplication, deletion and layout recovery across the editor and MCP. Contact-only props support copying and saving. The Locked Chest project includes a Contact hint behavior. Keep the compatibility reader for older layouts and scenes that store only rules.

Behavior reuse now follows named callbacks and both collision partners. [Preview Duplicate](help/03-selection.html#duplicate) and [behavior previews](help/51-mcp.html#reuse) show rule changes. Recovery includes Game Settings and UI Designer drafts. Validate external prop links when moving between rooms. Use a multi-prop prefab for a chest with a separate moving lid.

| Area | Implemented | Check |
| --- | --- | --- |
| Object execution | Timers preserve the originating object and saved timer state. Behavior groups can be saved through MCP. | Start the same delay on two objects and inspect both self counters. |
| Game Flow validation | Typed choices and destinations, timed-screen settings and loop detection on both branch outputs. | Check invalid drafts and play an existing menu with Enter. |
| Linked props | File-specific identities, override previews, selective refresh, revert and unlink. | [Refresh a linked property](help/39-beacon-run.html#prefab) and undo it. |
| Assets | Dependency search, source import, rename, recovery, replacement and deletion of unused records. | [Repair a dependency](help/44-project-assets.html#repair) and rebuild. |
| Game Flow workspace | Branch tests for variables, inventory and flags plus reusable screen groups. | [Finish Locked Chest](help/34-game-flow.html#branch) and follow Gold to the result screen. |
| MCP and examples | Structured editing, preview, confirmation and inspection for the same workflows. | Follow the [MCP guide](help/51-mcp.html#flow-edit) and run the example tour. |

**Gameplay examples**

The [desktop and MCP checks](tests/check_mcp.py) and [SD player checks](tests/check_gameplay.py) use a single gem immediately right of the player.

1. **Finish after the final answer.** [Last-gem questions](help/35-gameplay-nodes.html#last-gem) wait for chained answers, preserve explicit endings and respect checkpoint restores in desktop Play and the SD player.
2. **Report the actual inventory.** [Scene inspection](help/51-mcp.html#tile-inventory) returns live item quantities in `state.bag` after granting, spending and restoring items.

Custom tile objectives.** Choose [Rules](help/11-tile-games.html#goal) in Game and sprites or use [tiles.edit](help/51-mcp.html#tile-goal). The Reach exit preset connects Enter zone to End game. [Exit Run](examples/Exit%20Run.picoscene) demonstrates a locked gate. The Picoware MicroPython simulator completed the exported game with zero gems, a collected bonus gem and a skipped bonus gem. Older scenes keep Collect all gems and its reachability checks.

Dialogue resumes the unfinished move and overlapping zone events. [Exit checks](help/11-tile-games.html#exit-checks) catch blocked, disconnected and cropped exits. Endless games remain playable with a warning. New tile saves tolerate cosmetic edits. [Save compatibility](help/35-gameplay-nodes.html) covers older builds.

| Creator task | Controls and example | Acceptance check |
| --- | --- | --- |
| Patrol and pursue | [Gate Patrol](help/11-tile-games.html#route) and `tiles.actor` | Draw a patrol, detour around a wall, signal contact and resume. Preserve the waypoint on restore. Direct chase remains available. |
| Carry chosen state | [Key Delivery](help/34-game-flow.html#carry) and `flow.edit` | Bring the key, a flag and a counter to a second Level. Leave the local switch behind. Reset on replay. |
| Track quests | [Track quest](help/39-beacon-run.html#tracking), `stage` and `trackQuest` | Branch on delivery stage. Award one Medal and keep the watch objective. |
| Reuse an enemy | [Guard Duty](help/36-live-props.html#enemy), `object.behavior` and `strike` | Inspect two independent health values. Defeat each guard once, collect two drops and undo a preset placement. |
| Configure a weapon | [Target Practice](help/22-gameplay.html#weapon) and `game.settings` | Set cooldown, damage, magazine and reload. Count misses, named hits and defeats alongside aggregate Hit and Out. |

See the [tool mapping](help/51-mcp.html#kit) for structured inputs and Play inspection.

Try [Split branches and Signal or timeout](help/49-subgraphs.html#outcomes) in [Gem Signals](examples/Gem%20Signals.picoscene). Splitting uses ordinary functions to preserve the original condition and action order. Shared inputs currently link compatible values within one scene. Try [Gem Rewards](examples/Gem%20Rewards.picoscene) for two callers passing different Music and Sound FX inputs to one function. A node ID survives changes in execution order, extraction, save and reopen. A fresh copy gets its own ID.

**More playable examples**

The [current presets](help/23-node-editor.html#presets) expand into existing object events and ordered scene rules. The editor keeps the library, favorites and recent choices on the creator’s computer. A game can run without that library. Keep existing projects and saved groups readable as the runtime grows.

The [example guide](help/52-example-games.html) includes the Courier prefab. Run the [MCP tour](examples/play_examples.py) in a temporary workspace to play scenes, check builds and try a shared Sound FX edit with preview and Undo.

[Timed Gate](examples/Timed%20Gate.picoscene) connects a crate to a door for five seconds. Free props have persistent IDs, and a switch controls one prop in its own 3D room. Opening disables visibility, interaction and collision together. [Play Inspector](help/05-play.html#inspector) displays the timer and recent events. [Integer counters](help/22-gameplay.html#counters) work in 2D and 3D, survive travel through doors and reset on restart. A destination Level can [carry selected state](help/34-game-flow.html#carry).

[Beat the Clock](examples/Beat%20the%20Clock.picoscene) uses [compound conditions, Else and named timers](help/22-gameplay.html#clock) in scene rules. The challenge checks the score and move count once at the deadline. The inspector shows active timers and the chosen branch.

[Shield Practice](examples/Shield%20Practice.picoscene) uses [nested subgraphs](help/49-subgraphs.html) with per-object shields and health. The Node Editor can extract actions, find callers, rename a definition or detach a copy. Mechanics presets cover Do Once, two timer behaviors, branching, sequences and collection rewards. The desktop and SD players support separate success and denial events for interactions.

[Twin Locks](examples/Twin%20Locks.picoscene) uses a prop-specific Object event, compound conditions, Else and a named signal. Pick targets in the 3D view to control visibility, collision and interaction independently.

[Market Day](examples/Market%20Day.picoscene) combines enter and leave zones, local and shared flags, branching questions, inventory costs, seeded loot, a checkpoint and a named save. [Gameplay nodes guide](help/35-gameplay-nodes.html)

[Switchyard](examples/Switchyard.picoscene) adds live prop motion, direct NPC steering, spawning and collision events. The [offline guide](help/36-live-props.html) covers reusable prop groups with embedded rules, health, HUD design, tone tracks and live node tracing. Desktop Play and the Picoware SD player can stream nearby free scenery meshes. The simulator activated 12 of 625 placed crates at the start, 10 after walking 22.8 units, and the original 12 on return. Terrain, billboards and interactive props remain resident. The earlier PicoCalc run reproduced the same active counts.

[Cloud Run](examples/Cloud%20Run.picoscene) exercises the tile platform controller, animation states, layers, camera and reward functions. [Round Trip](examples/Round%20Trip.picoscene) exercises patrol routes and navigation around static obstacles. The [guide](help/37-game-mechanics.html) covers control bindings, cooldown groups, delayed interactions, expressions and desktop breakpoints. Both examples passed scripted desktop, simulator and PicoCalc checks.

[Sky Ferry](examples/Sky%20Ferry.picoscene) combines per-instance functions, state transitions, collision masks, moving platforms, 3D cameras, weather, shops and profiling in one [3D walkthrough](help/38-sky-ferry.html). The SD runtime groups streamed scenery in cells and shares active mesh buffers.

[Gem Patrol](examples/Gem%20Patrol.picoscene) demonstrates [2D actor and enemy authoring](help/11-tile-games.html#actors). Each map supports up to 16 actors with individual sprites, step intervals, contact damage and named signals. The desktop and SD players support stationary characters, horizontal and vertical patrols, direct pursuit, and restoring movement state. [Gate Patrol](examples/Gate%20Patrol.picoscene) adds a bounded search around walls, editable patrol points and a return to the route after contact.

[Beacon Run – Harbor](examples/Beacon%20Run%20-%20Harbor/Beacon%20Run%20-%20Harbor.picoproject) is a three-room quest. Use the [walkthrough](help/39-beacon-run.html) to connect doors, edit linked props and collision boxes, test sight cones, trigger animation cues and reload progress after a compatible rebuild.

</details>

<a id="node-editor-and-mcp-progress"></a>

<details>
<summary>MCP operations by workspace</summary>

Use [studio.coverage](help/51-mcp.html) to check the running build. Tracker tools depend on the installed libraries. The optional trusted UI mode adds controls for the command palette and visible widgets.

| Creator action | MCP operation |
| --- | --- |
| [Browse level tabs and organize groups](help/51-mcp.html#explorer) | `project.inspect`, `project.from_scene`, `project.organize`, `studio.panels` |
| [Find and edit object triggers](help/51-mcp.html#object-triggers) | `graph.presets`, `graph.add_step`, `graph.update_node`, `graph.list` |
| [Override or reset node and level code](help/23-node-editor.html#code) | `graph.list`, `graph.update_node` with `codeScope` and `code` or `resetCode` |
| [Share a cutscene or insert a camera keyframe](help/51-mcp.html#cutscene-actions) | `graph.update_node` with `shareFromId` or `insertKeyMs`, `play.inspect` |
| [Create a friendly actor or enemy and test contact](help/51-mcp.html#actors) | `tiles.actor`, `tiles.inspect`, `play.inspect` |
| Move and resize notes in Music, Sound FX and MIDI | `audio.note`, `midi.notes`, `studio.panels` |
| [Preserve and export an imported MIDI file](help/51-mcp.html#save-music) | `midi.read` with `includeOriginal`, `midi.convert` with `includeSource`, `midi.write` with `original` |
| [Arrange, audition and publish longer songs](help/51-mcp.html#timeline) | `audio.arrange`, `midi.convert` with `arrange`, `midi.render` with `startTick`, `audio.music.add/edit`, `audio.fx.add/edit`, `studio.panels` with `arrange` |
| [Draw a MIDI controller or pitch bend ramp](help/51-mcp.html#lanes) | `midi.lane`, `midi.write` |
| [Route a typed call to named success and denial paths](help/49-subgraphs.html#result) | `graph.route_result` |
| [Paint tile maps, resize layers and edit sprite frames](help/51-mcp.html#tiles) | `tiles.inspect`, `tiles.edit` |
| [Add or edit UI Designer HUD elements and room panels](help/51-mcp.html#layers) | `hud.inspect`, `hud.edit` |
| [Read recent workspace files and session logs, show walkthrough steps, repeat a check or close a saved session](help/51-mcp.html#session) | `studio.welcome`, `studio.log`, `studio.walkthrough`, `studio.repeat`, `studio.quit` |
| [Build a city](help/51-mcp.html#city), edit roads and lots by ID, save the new scene | `scene.new`, `city.inspect`, `city.import`, `city.place`, `city.full`, `scene.save` |
| [Edit poses, paint RGB565 textures, project UVs and bake billboards](help/51-mcp.html#motion) | `asset.inspect` and `asset.edit` |
| [Manage panels, saved layouts and pie menus](help/51-mcp.html#workspace), search the guide and check access mode | `studio.panels`, `studio.layout`, `studio.pie`, `studio.help`, `studio.about` |
| Debug, focus the game or play in a separate window | `play.start` with `mode`, `play.focus` |
| [Export C++ and materials, reuse a package profile and install on PicoCalc](help/51-mcp.html#delivery) | `build.header`, `build.profile`, `build.package`, `build.devices`, `build.install` |
| [Generate a model or edit mesh triangles](help/51-mcp.html#models) and organize the Asset Library | `asset.generators`, `asset.generate`, `asset.inspect`, `asset.edit`, `asset.organize` |
| [Generate or regenerate terrain](help/51-mcp.html#terrain), sculpt, scatter and save to the library | `terrain.inspect`, `terrain.generate`, `terrain.sculpt`, `terrain.scatter`, `terrain.save` |
| [Edit object properties](help/51-mcp.html#properties), copy behavior or change the player start | `object.inspect`, `object.update`, `object.event`, `object.copy_behavior`, `scene.duplicate`, `scene.player` |
| [Inspect preferences](help/51-mcp.html#preferences), change the viewport or browse Undo history | `studio.settings`, `studio.view`, `studio.history` |
| [Create and link rooms](help/51-mcp.html#levels) or choose the opening scene | `project.create_level`, `project.open_level`, `world.inspect`, `world.update`, `project.set_opening` |
| [Save and update linked props](help/51-mcp.html#prefabs) or inspect project progress and build output | `prefab.save`, `prefab.insert`, `prefab.update`, `project.dashboard`, `build.output` |
| Copy a legacy project or make a project from the current scene | `project.upgrade`, `project.from_scene` |
| [Define game keys](help/53-input-manager.html), choose named actions and test key transitions | `project.boards`, `project.inspect`, `project.settings`, `graph.presets`, `graph.update_node`, `play.input`, `play.inspect` |
| Check reachability, inspect a shared asset or change project and game settings | `project.inspect`, `project.asset_read`, `project.boards`, `project.settings`, `game.settings` |
| [Repair, replace or rename a project asset](help/51-mcp.html#asset-repair) | `project.asset` |
| Play Game through its menu and compare estimated room budgets against included levels | `play.project`, `play.input`, `play.inspect`, `play.stop`, `build.budget`, `build.check` |
| [Share, rename, locate, unlink or restore a saved Music or Sound FX clip](help/51-mcp.html#shared) | `audio.shared`, `midi.render` |
| Choose a function’s Music and Sound FX inputs and change the clips on a call | `graph.set_parameters`, `graph.set_arguments` |
| Copy a node ID, follow it across edits, and connect by ID | `graph.list`, `graph.update_node` with `nodeId`, `inputId` or `shareFromId` |
| Select, arrange, hide, isolate and lock props | `scene.objects`, `scene.select`, `scene.arrange`, `scene.visibility` |
| [Resolve a pending scene graph](help/51-mcp.html#draft) | `studio.status`, `graph.draft`, `studio.undo` |
| [Restore an unsaved workspace copy](help/51-mcp.html#recovery) | `studio.recovery`, `scene.save` |
| [Record and audition a take](help/51-mcp.html#live-midi) | `midi.ports`, `midi.live`, `midi.convert`, `midi.write` |
| Look up command mappings, stable IDs and gaps by workspace | [`studio.coverage`](help/51-mcp.html#coverage), `studio.commands` |
| [Preview, add and replace clips by node ID](help/51-mcp.html#clip-edit) | `audio.music.add`, `audio.fx.add`, `audio.music.edit`, `audio.fx.edit` |
| [Set a breakpoint, step, read the final score and capture the game view](help/51-mcp.html#debug) | `play.breakpoint`, `play.inspect`, `play.set_counter`, `studio.capture` |
| Browse the Node Library, insert a mechanic or drag Music and Sound FX onto the graph | `graph.presets`, `graph.insert_preset`, `graph.place_clip` |
| Inspect execution sockets and value types, share values by dragging a diamond, detach or reconnect | `graph.list`, `graph.update_node` with `shareFrom` or `input` |
| Add or remove nodes, change action order, split one decision into two sequences | `graph.append`, `graph.remove`, `graph.reorder`, `graph.split_branches` |
| Extract actions or rename a subgraph and its callers | `graph.extract`, `graph.rename` |
| View music, FX, timer and flag status on nodes or change a paused counter | `play.inspect` with `liveValues`, `play.set_counter` |
| Inspect Game Flow, [edit connections and groups](help/51-mcp.html#flow-edit), check routes and save the manifest | `flow.inspect`, `flow.edit`, `flow.check`, `flow.save` |
| [Configure an enemy, transfer level state or edit a weapon](help/51-mcp.html#kit) | `object.behavior`, `graph.add_step`, `flow.edit`, `game.settings`, `play.inspect` |

The [palette inventory](scene/command_coverage.json) maps editor commands to their related tools. [Gameplay shortcuts](help/42-ribbon.html#gameplay) cover audio, interface layers, tile actors and graph menus. Use [studio.layout](help/51-mcp.html#ribbon) to preview or confirm changes to mode, groups and pins. The MCP test fails if the running editor exposes an unreviewed command, an empty mapping or an unknown tool name.

A mapping can cover part of a workflow. Welcome lists only recent workspace documents. View Log returns up to 500 lines from this session. Opening the desktop log folder requires trusted UI mode and confirmation. Package and Reveal returns the ZIP path.

</details>

<a id="coverage"></a>
<a id="mcp-tools-for-the-whole-editor"></a>
<a id="first-mcp-workflow"></a>
<a id="final-playthrough-using-only-tools"></a>

<details>
<summary>MCP coverage audit and end-to-end playthrough</summary>

**Desktop audit results**

The [inventory](scene/command_coverage.json) maps 137 palette commands and 25 additional workflows to 148 distinct tool names. One palette mapping is partial (Package and Reveal). Use `studio.coverage` and `tools/list` to check availability in the running build. The [MCP tests](tests/check_mcp.py) flag stale commands, missing links, duplicate IDs and unknown tools. Record tested behavior separately below. Add new context menus, gestures and dialog operations to the manual workflow inventory.

| Workflow | Verified behavior | Scope |
| --- | --- | --- |
| [Scene graph drafts](help/51-mcp.html#draft) | Preview and confirm Apply or Revert. Reject stale, invalid or mismatched edits. Undo and Redo the applied graph. | Other pending edits remain separate. Finish them before applying the graph. |
| [Live MIDI](help/51-mcp.html#live-midi) | Monitor a selected port, record or cancel a take, audition, undo, redo and release ports. | Physical ports require explicit selection in device mode. See [keyboard results](#keyboard). |
| [Session recovery](help/51-mcp.html#recovery) | List and preview unlocked workspace copies. Confirm an unchanged snapshot and save to a new path. | The original remains intact. Welcome handles copies outside the workspace. Review recovered layer, flow and settings drafts in their editors. |
| Package and Reveal | Build a ZIP and return its path. | This palette link remains partial. Opening the desktop folder is up to the client. |

**Coverage criteria**

The local [stdio](https://modelcontextprotocol.io/specification/latest/basic/transports) server runs in an approved workspace. Use [MCP tool discovery and calls](https://modelcontextprotocol.io/specification/latest/server/tools) to check inputs, results, game type, selection, pending changes and disabled operations. Check stable IDs and versioned schemas with an actual client. Keep editor operations on the UI thread and report the active selection and pending drafts.

Use the [command palette](scene/editor_palette.hpp) as the first inventory. Include canvas gestures, context menus, inspectors and dialog fields that have no palette command. Give each operation a stable ID independent of its label. Route the UI and tools through the same validated editor commands on the UI thread. Accept explicit arguments for choices normally made in dialogs.

| Coverage checklist | Operations to check |
| --- | --- |
| Projects and workspace | Create from a starter, open, inspect, upgrade, save, archive, recover, manage rooms, Game Flow, settings, views, selection, shortcuts, help and history. |
| Scenes and assets | Place, transform, group, paint tiles, edit terrain and cities, manage cameras, import and edit meshes, materials, UVs, textures, sprites, animations and prefabs. Find usages and relink assets. |
| Gameplay and UI | List node types and ports, create, connect, reorder and remove nodes. Edit object events, scene rules, subgraphs, presets, input, HUD and menus. Check rules, apply or revert drafts. |
| Audio and MIDI | Create and edit Music and Sound FX separately, change notes and controllers in batches, route ports, record, audition, stop, convert, import and export. |
| Testing and delivery | Play, send game input, pause, inspect state, capture a frame, trace nodes, set breakpoints, stop, read Problems, check compatibility, build, export, package, install and verify. |

Track each operation against its tool, supported contexts and a test. Count missing mappings per workspace. Fail the coverage check when a new UI operation has no mapping. A tool that only opens a dialog leaves the task incomplete.

- Return stable object, node and clip IDs, document revision, changed fields and diagnostics with the affected IDs. Report job progress, cancellation and output paths for long operations.
- Preview a batch before applying it. Reject stale revisions and conflicts with pending edits. Apply a valid batch in one Undo step. A failed batch leaves the document intact.
- Keep file access within approved locations. Show tool activity and allow the creator to stop a session. Require explicit authorization for destructive changes, overwrites and device installation. Keep external effects separate from undoable edits.

**First MCP workflow**

Use a disposable copy of Gem Audio. The [stdio integration test](tests/check_mcp.py) exercises these calls.

1. Call `scene.open`, `scene.inspect` and `graph.list`. Read the scene revision and the indexes of the Firefly and Crystal nodes.
2. Use `graph.update_node` to change Crystal's step length from 60 to 80 ms. Validate with `graph.check`. The music stays at 125 ms per step. Retry with the old revision and expect a conflict with no further edit.
3. Call `play.start`, send Enter and three Right presses with `play.input`, then read `play.inspect`. Expect score 1, one Crystal trigger and a single Firefly loop. Stop Play.
4. Undo from the editor and read back 60 ms through MCP. Redo, save a copy and reopen it. The effect now uses 80 ms. Compare with the same edit made by hand.

**Delivery playthrough passed**

The [MCP delivery test](tests/check_mcp_delivery.py) checks clip previews, stale revisions, Undo, breakpoint stepping, game captures, saved node IDs and execution traces. Run it with the editor path and an empty output directory. Extract each ZIP’s player module and matching data file under `picoware/apps/games/` in one temporary directory. From there run [the simulator check](tests/mcp_delivery_sim.py) with Picoware’s desktop MicroPython and pass the Picoware root as the script argument. Include the games directory, simulator, simulator hardware and MicroPython source directories in MICROPYPATH.

The silent simulator recorded a music start, four pickup effects, a stop and one restart in Gem Trail. Key and Door played the effect on denial and on success, then entered the second room. This checks action dispatch with audio unavailable. Physical sound, timing and MIDI input still need hardware verification.

**Steps to reproduce**

1. Have the agent create a Gem Trail project, import a MIDI song and extract a short rising phrase as a separate FX clip. Disable the built-in pickup sound. Create and wire both nodes, then run **Check rules**.
2. Collect four gems. Expect one pickup effect per gem, one music loop and a clean stop on victory. Restart, check the loop starts once and repeat with audio unavailable. Save, reopen and compare the graph, clip references and trace.
3. Reuse the effect in a 3D door interaction. Test a denied attempt and a successful unlock. Package both games and run them in the simulator without Studio or a MIDI connection. Record physical board results separately.

</details>

<a id="more-versatile-game-logic"></a>
<a id="compatibility-checks-before-exposing-new-nodes"></a>

<details>
<summary>Graph routing and compatibility checks</summary>

The [graph compiler](scene/node_graph.hpp) must preserve execution order when nodes move. Exercise compatible value ports, shared defaults, ordered sequence outputs and both paths of multi-action branches. Test missing references, wrong types, immediate cycles, cancellation and signal timeouts.

[Route result](help/49-subgraphs.html#result) keeps the nonzero and zero exits. [Route integer result](help/49-subgraphs.html#integer) tests one to eight distinct values in order and follows the fallback on a miss. Both commands forward referenced outer parameters. The generated calls and Else branches use the existing rule format.

The **Item reward** preset passes an item, quantity and Sound FX into a nested call. Save Group includes the reachable functions and their signal, timer and answer handlers. After insertion and reopening in a different level, desktop Play and the SD dispatcher agreed on call order, quantity, return value, effect and the selected exit for denial, a single item and a bonus. The desktop breakpoint also exposed the live counter and running timer. Physical checks remain under milestones 19 and 20.

To repeat the [simulator check](tests/routing_sim.py), set `STUDIO_ROUTE_CAPTURE` to an empty directory and run `ctest --test-dir build -R '^mcp-workflows$'`. In that directory, run the script with Picoware’s desktop MicroPython and pass the Picoware root as its argument. The script loads the exported `routed.py`, checks that the two pickup notes reach a recording audio sink once, then repeats the pickup without an audio sink. It opens `callbacks.py` on a second level and checks that signals survive a typed return, wait for the caller to finish and start exactly one delayed reward despite matching handler names in that level.

Keep existing scenes, groups and saves readable. Compile simple graphs to today's ordered rules. Version any new runtime representation and update [desktop Play](scene/gameplay.cpp) and the [SD player](scene/gameplay.py) together. Compare action order and state with and without audio. Keep MIDI devices, the MCP server and graph layout out of the packaged game.

1. Extend the event or rule schema, validation and graph compilation together. Keep the allowed operations explicit for rooms, tiles and arenas. Check existing scenes and saved groups after opening, editing and saving them in the Node Editor.
2. Keep desktop Play and the exported PicoCalc app in sync. Exercise the same small scene in both paths and compare action order, messages, state, transitions and restart. Include failed conditions and a missing target.
3. Export compact IDs and bounded runtime data. Measure heap and frame time with many links and concurrent timers in the simulator and on PicoCalc. Keep graph layout and library metadata out of the game.

</details>

<a id="audio"></a>
<a id="current-build"></a>
<a id="existing-playback-format"></a>
<a id="two-audio-node-families"></a>
<a id="midi-for-music-and-sound-fx"></a>
<a id="midi"></a>
<a id="help-and-examples"></a>

<details>
<summary>Audio Studio, MIDI, tracker and chip support today</summary>

The [composer](help/43-audio-studio.html) is available under **Gameplay → Audio Studio**. [Gem Audio](examples/Gem%20Audio.picoscene) contains the Firefly loop and Crystal pickup sound. Desktop and simulator checks cover composition and playback rules. Export WAV renders a listening copy on the desktop. Game packages still use the existing tone player.

**Bundled sources** · [Firefly.mid](examples/Audio/Firefly.mid) includes a nine-point CC 11 ramp. [Crystal.mid](examples/Audio/Crystal.mid) covers Sound FX. [Skyline.xm](examples/Audio/Skyline.xm) has separate lead and bass columns. The [example walkthrough](help/52-example-games.html#sources) shows the correct step sizes. The MCP test compares the converted notes with Gem Audio and Cloud Run, skipping XM on builds without tracker support.

**Controller lanes** · Music and Sound FX can inspect, replace or clear an inclusive tick range on one track and channel. The [MCP tool](help/51-mcp.html#lanes) uses the same operation. Ramps support all 128 CC numbers and 14-bit pitch bend with a limit of 4,096 points per edit. CC 11 expression scales CC 7 volume in desktop rendering. Use MIDI export to preserve automation. Game clips keep timed pitches only.

**MIDI and tracker limits**

Both tabs support [MIDI editing](help/50-midi.html) and conversion. Export MIDI to retain the full arrangement. The tone conversion keeps one pitch per step. Desktop playback approximates instruments. Linux ALSA supports live ports, recording, monitoring, Thru, Panic, button learning and clock controls.

[libopenmpt](https://lib.openmpt.org/doc/classopenmpt_1_1module.html) supplies row order and playback timing for up to three minutes. The test suite creates XM, IT, MOD and S3M files, imports their notes and converts them to game clips. Conversion omits samples, effect columns and tuning.

Desktop preview includes NES pulse, Game Boy wave and SID saw models. Studio generates SN76489, YM2413 and YM2612 register logs using the [VGM format](https://github.com/vgmrips/vgmplay-legacy/blob/master/VGMPlay/vgmspec171.txt). [Game Music Emu](https://github.com/libgme/game-music-emu) enables only the working emulators detected on this computer. These voices are available for desktop preview and audio export.

**Game playback format**

The [published Track manager](https://github.com/pico-game-engine/pico-scene-studio/blob/cd2751626758e53c0900f4a36f70e4a7ad9fffcf/help/36-live-props.html#audio) already previews tones and saves presets on the creator’s computer. **Play sound** and **Loop music** each store a copy of a sequence. **Stop music** ends a loop. A fixed-step sequence has up to 32 steps, one shared step length of 40–2,000 ms and pitches of 40–5,000 Hz. Zero means silence.

[Song timelines](help/43-audio-studio.html#timeline) use a separate T1 clip. Each used pattern is stored once with pitches and durations at 480 ticks per quarter note. Zero is a rest and a negative pitch extends the previous note. The order and half-open loop range refer to positions starting at zero. The editor labels the first and last included positions starting at one. Once-only playback includes the tail. The project keeps names, unused patterns and MIDI sources out of the game data.

Desktop Play has separate music and effect outputs. The [Studio SD player](https://github.com/pico-game-engine/pico-scene-studio/blob/cd2751626758e53c0900f4a36f70e4a7ad9fffcf/scene/gameplay.py#L691-L719) schedules one tone at a time, gives effects priority and resumes the melody at the next note. This is the current player policy. The board may support other playback methods.

**Editor and playthrough checks**

- Open a clip from its node. Check the [Music piano roll](help/43-audio-studio.html#music), [Sound FX curve](help/43-audio-studio.html#fx), exact Hz values, rests, Undo and draft isolation. Use **Test FX** to hear how a pickup interrupts a loop on a single output.
- Compare a 16-step, 120 BPM bar against a two-second loop. Disable the built-in pickup sound. Save, reopen and collect a gem. Check one effect and one score increment per pickup, a clean stop at victory and one loop on restart.
- In [Project tracks](help/43-audio-studio.html#reuse), identical tracks can share storage while nodes keep the chosen version. **Use track** and **Apply** update the chosen node. **Cancel** must leave it unchanged. Open an older inline clip and verify the same pitches and timing.

**Node behavior**

Use **Loop music** and **Stop music** for loops. Music also supports play once, pause, resume, playback checks and beat, bar and completion events. Use **Play sound**, **Play chime**, **Stop sound FX**, **Play if quiet** or playback checks for effects. Test independent drafts, clip type validation, Else branches, subgraphs and cancellation. Changing one clip must leave the other unchanged.

For example, **Game starts → Music · Loop Firefly** and **Item picked up → Sound FX · Play Crystal** run independently. A fourth pickup can also stop the music without cutting off Crystal. A victory message must still appear with audio disabled. Schedule gameplay events from the game clock so a missing speaker cannot block a branch.

With each editor change, update [Audio Studio](help/43-audio-studio.html), the [Node Editor](help/23-node-editor.html) and the [node reference](help/48-node-reference.html) where affected. Use Gem Audio for a numbered example and capture the actual editor. Link new MIDI tasks from [Help Contents](help/00-start.html). After building, check links, images and searches for “MIDI”, “record”, “piano roll”, “Sound FX”, “music loop” and “pickup sound”.

</details>

<a id="keyboard"></a>
<a id="live-midi"></a>

<details>
<summary>Physical MIDI keyboard and live recording checks</summary>

**25 December 2026** · Linux defaults to ALSA. The optional RtMidi backend compiled against RtMidi 6 on Linux. The recorder monitors polling gaps, releases pending notes on disconnect and stops following a lost clock after 750 ms. Polling gaps alone cannot measure physical key latency.

**Linux results, 24 December 2026**

- A physical Digital Keyboard connected through ALSA delivered 32 note presses and 32 releases to Studio. The recorded take converted into separate Music and Sound FX edits on a disposable Gem Audio scene. Both edits passed graph checks and Undo. The session released its input.
- A separate isolated ALSA receiver captured two controller messages from the playback path. The recorded interval was 90 ms and the received interval was 89 ms in this run. This checks software routing only.
- The docked recorder restored the selected Digital Keyboard after leaving and reopening MIDI. The input was connected during a 90-second check, with no physical key presses captured in this run. An isolated ALSA source delivered a press and release to the dock. Reopening its temporary MIDI export showed a complete note with positive duration on track 2.
- External instrument playback, audible output, sustain and other keyboard controls, clock sync and physical unplug and reconnect behavior still need verification.

Open Gem Audio, right-click Play sound and choose Open Audio Studio → MIDI…. Pick the input, check channel and velocity, then record and release a chord. End the take, choose Arpeggio and use the tones. Apply the change and collect a gem. Repeat on the Music node and verify the effect stays independent. Test replugging with Refresh ports.

**Recorder audit follow-up** · The [Recording tab](help/50-midi.html#takes) and MCP transport support first-note start, count-in, manual latency compensation, a system-bell metronome, loop passes, overdub and replacement. Local recovery copies protect recorded takes. Export MIDI or Save to project keeps a portable source. Test coverage includes missing clock pulses, held-key releases, quantization, filtered event editing, silent conversion and reopening a node draft. Physical checks below remain separate.

**Milestone 28 · Beat Foundry and Live MIDI**

- The [Linux ALSA test](tests/check_alsa.py) passed a recorded take with incoming clock, Thru echo blocking, a held-key disconnect, reconnect, explicit SysEx and outgoing clock on isolated software ports. See the [measurements and remaining checks](FOUNDRY_VALIDATION.md).

- [Beat Foundry](help/66-beat-foundry.html) exercises the chart editor, lane input, chip music, sprite timing, scoring signals, retries and Game Flow. The separate Rhythm Game preset and new levels start empty. [Editor and MCP checks](tests/check_foundry.py) cover blank projects, MIDI conversion, preview, Undo, persistence and packaging.
- The [Picoware simulator replay](tests/foundry_sim.py) failed and retried the first machine, then scored 364 Perfect hits across five stages including the boss tempo change. The seven-lane replay checks the pitch, start and tail of each cue. The 13 pairs use one pitch each, giving 351 attacks in a full successful run. The [seven-lane PicoCalc run](FOUNDRY_VALIDATION.md#seven-lane-timing-check) matched all 351 pitches with a maximum start delay of 36 ms. Physical input latency and sound remain open.
- The dock and MCP share clock, Start, Stop, Continue, [Song Position Pointer](https://midi.org/summary-of-midi-1-0-messages), Learn targets and Thru echo filtering. Virtual input covered a chord, sustain, CC, a pad, resuming at tick 960 and five rejected return messages. Live SysEx requires explicit selection and one transfer. File playback skips it.
- The desktop workflow requests RtMidi on Windows and macOS and checks the installed backend. Verify those packages on their respective runners. Physical keyboard, synth, clock-source switching and unplug checks are deferred on all three platforms.

**Live recording acceptance criteria**

1. List and reconnect MIDI inputs and outputs on Linux, Windows and macOS. Route by port, track and channel. Provide input monitoring, a message monitor, optional Thru with feedback protection and a panic control that releases held notes.
2. Record in real time or step by step with count-in, metronome, latency compensation, loop overdub and replace. Let **MIDI Learn** bind keys, pads, knobs and transport controls to either tab. Store local port assignments separately from portable project mappings.
3. Send and receive MIDI Clock, Start, Continue, Stop and Song Position Pointer. Select one clock source. Handle clock loss, reconnect and cancellation predictably. Track support for [MIDI 1.0 messages](https://midi.org/summary-of-midi-1-0-messages) by input, output, recording and playback, including system messages and opt-in SysEx transfer.

**Pass when** a virtual loopback test captures a keyboard chord, sustain, knob movement and a pad effect with measured timing. On hardware, measure input latency, overdub a loop, replay to an external synth, interrupt and switch clock sources, unplug during a held note and reconnect without stuck or duplicate notes. Record virtual and physical results separately for each platform.

</details>

<a id="physical-audio"></a>
<a id="a0"></a>

<details>
<summary>PicoCalc speaker, input and timing checks</summary>

**Milestone 19 · Beat Foundry** · The original four-lane [native speaker run](FOUNDRY_VALIDATION.md) completed all five stages with 359 Perfect and five Good judgements. Picoware reported active notes, with a maximum poll gap of 55.1 ms. Physical key latency, acoustic timing, long-loop drift and listening quality remain open.

**Milestone 19 · Current playback path** · The [SD player](scene/gameplay.py) starts PicoCalc PWM notes with zero duration on board ID 3 and releases them on a later audio tick. A slow frame can delay that release. Other boards receive the note duration. On the referenced [MicroPython binding](https://github.com/jblanked/Picoware/blob/ab992746f224100ae2ae2c92e99283a1a035952c/src/MicroPython/audio/audio_mp.c#L121-L141) and [PWM implementation](https://github.com/jblanked/Picoware/blob/ab992746f224100ae2ae2c92e99283a1a035952c/src/MicroPython/audio/audio.c#L2265-L2309), a positive duration can block the caller. Check the installed firmware and measure the current build against the [silent baseline](#runtime-budgets).

1. Run the same short loop and pickup sequence in the simulator, then on PicoCalc. Compare movement with silence, music alone and rapid pickups in Gem Trail and a busy Beacon Run room. Include held input, a short tap during a long note, Back, restart and relaunch.
2. Log the longest gap between input polls, frame times, free heap before and after audio starts, missed notes and loop drift. Check the quiet baseline against the game’s frame budget. Record the board, firmware and build with the results.
3. Try rendering a short loop and effect to PCM WAV in Studio and playing them from SD with the existing [WAV player](https://github.com/jblanked/Picoware/blob/ab992746f224100ae2ae2c92e99283a1a035952c/src/MicroPython/audio/audio.c#L2629-L2685). Measure file-open delays, loop gaps, overlap and contention with scene loads. If compact tones need a nonblocking firmware API, track that dependency separately. Moving the same blocking call into a frame timer still stalls the frame.

**Pass when** a physical run shows input and rendering continue during sustained notes, the short tap registers, the game stays within its frame budget and Back stops all audio. Record the playback method, audible defects, measured drift and cost. Keep silent play available if audio fails.

</details>

<a id="shared-clips"></a>
<a id="arrangements"></a>
<a id="playback-controls"></a>

<details>
<summary>Shared clips, arrangements and game playback controls</summary>

**Project sharing · 25 December 2026**

1. [Audio Studio](help/43-audio-studio.html#shared) and [MCP](help/51-mcp.html#shared) link saved Music and Sound FX actions by room and node ID. Each shared clip has a stable project ID and a content ID for its current tones. Existing literals stay independent. Call arguments and Game Flow cues remain copies.
2. [Editor checks](tests/studio_tests.cpp) cover a previously unselected row, Shift+F10, cancellation, linking, Make unique and Undo. [Project checks](tests/check_mcp.py) reopen an archive with empty preferences, retain MIDI sources and restore independent playback after a missing link.
3. [Simulator checks](tests/shared_audio_sim.py) trigger the wooden doors in two packaged rooms. Both play 784 and 1047 Hz after a linked rename. After making the second use unique, changing the first to 440 and 523 Hz leaves the second intact. Tile levels load the same renamed music from a shared record.
4. Package Game stores repeated room tones in the `.dat` file and reads them by SD offset. Standalone scene copies embed their playback data. Build Output separates SD tone payload from the maximum per-room payload. Physical checks of shared clips remain under milestones 19 and 20.

**Milestone 25 · Editable arrangements and longer songs**

**Step 1 · Desktop checks passed on 25 December 2026.** [Export Original MIDI…](help/50-midi.html#original) recovers the exact imported bytes. **Export MIDI…** writes the edited events. Version 1 arrangements carry the original alongside absolute ticks, track events and conversion settings. Older arrangements still open with their saved events. The [MCP workflow](help/51-mcp.html#save-music) keeps the original when requested.

The [editor test](tests/studio_tests.cpp) imported Music and Sound FX, quantized notes, checked Undo and Redo, removed the input file and exported both originals from an extracted project archive. The [MCP test](tests/check_mcp.py) reopened a separate archive in a fresh process with empty preferences. Both originals matched byte for byte. Edited tracks retained channel numbers, same-tick controller order and tempo changes. The packaged game excluded the imported files. These checks ran on one Linux host without MIDI hardware.

**Steps 2–4 · Editor, MCP and playback checks on 25 December 2026**

| Step | Result |
| --- | --- |
| 2 · [Song timeline](help/43-audio-studio.html#timeline) | Duplicated and reused named patterns, edited and snapped a selection, checked Undo, cancellation, save and reopen. Rests, ties across a bar, loop markers, cursor audition and exact 441 Hz tones passed. Full-take conversion retained 40 notes. The original MIDI stays editable independently. |
| 3 · Playback | [Desktop Play](tests/studio_tests.cpp) and the [SD player test](tests/check_gameplay.py) checked the millisecond before and at each beat deadline. One intro beat and ten four-bar loops at 500123 µs per beat produced 161 beats and 40 bars. A once-only cue stopped and emitted one completion. |
| 4 · Target limits | A timeline allows 32 patterns, 64 positions, 256 stored events, 4096 played events, 4096 playback bytes and 180 seconds per pass. The [MCP test](tests/check_mcp.py) rejected the 257th event by pattern and position. The SD package contained the used playback patterns without their editor names or MIDI tracks. [Gem Audio](examples/Gem%20Audio.picoscene) still uses the fixed-step reader. |

**Audit follow-up** · The editor keeps timeline drafts and Undo history across Music and Sound FX switches. **Use tones** on an arrangement node returns to the fixed grid and publishes the converted clip. A standalone scene rejects a conflicting MIDI source before saving. The MCP test renamed the second clip and recovered both originals after reopening. The event count includes unused patterns. Loop validation checks the marked region, and nested MIDI settings must match the source. In the SD player test, a simulated speaker played the entire 200 ms effect and resumed music during dialogue. The physical run below predates these fixes.

**Physical PicoCalc · Pico 2 W, Heap mode** · The temporary compiled SD game counted 22 beats and one completion across 29 gameplay calls. Calls averaged 215 ms and peaked at 263 ms. The separate clock test skipped drawing and sound output. At 231123 µs per beat the same intro and ten loops counted 161 beats and 40 bars in 37.213 s, with at most 7 ms of observed beat delay. The two-beat closing cue stopped once in 1.001 s. This measures scheduling only. Audible output and timing under rendering load remain separate checks. The temporary module and data were removed.

**Remaining portability check** · Open the same project archive on a second machine without MIDI devices. Compare both exported originals byte for byte and reopen both edited sequences through the editor and MCP.

**Milestone 26 · Playback controls**

[Audio Studio](help/43-audio-studio.html) supports repeats, stepped arpeggios and bounded pitch variation. Scene rules queue a replacement at a bar, emit beat markers, fade music and keep the same startup music across linked 3D rooms. Set priority, cooldown and repeat behavior per effect. [Play Inspector](help/51-mcp.html) reports interruptions and skipped triggers. Timing advances with audio disabled. Volume ramps use desktop audio or PicoCalc PWM. Other boards use timed stops.

**PicoCalc** · The temporary SD game skipped a lower-priority effect, completed one effect, reported a bar and a marker, faded the queued loop and restored volume on exit. The 18 calls averaged 190 ms and peaked at 357 ms. Audibility and input latency remain separate checks under milestone 19.

</details>

<a id="file-checks"></a>
<a id="m1"></a>
<a id="conversion"></a>

<details>
<summary>MIDI file compatibility and desktop conversion</summary>

**Milestone 27** · The [MIDI editor](help/50-midi.html) supports a 16-step drum grid, note-range edits with swing and quantize strength, and controller and bend ramps. Conversion reports include peak voices, muted steps and trimmed duration. The offline bank uses original synthesized patches for 16 program families and generated percussion. WAV export uses the same bank. For a two-voice test at 125 ms per step, all four arpeggiated steps in the compiled SD player matched the conversion preview in the MicroPython simulator. This checks event timing and pitches. Physical speaker quality remains under milestone 19.

**File test matrix**

- Read and write [Standard MIDI Files](https://midi.org/standard-midi-files) (`.mid`, `.midi`). Cover format 0, simultaneous tracks in format 1 and independent sequences in format 2. Support ticks per quarter note and SMPTE time divisions. Preview track, channel and range selection before importing.
- Handle all 16 channels, notes with attack and release velocity, program and bank changes, control changes including sustain, pitch bend, channel and polyphonic pressure, and registered and non-registered parameters. Keep time and key signatures, names, markers, lyrics and tempo changes. Preserve unknown metadata and System Exclusive data without automatically sending it to a device.
- Export a song, selected tracks or a single effect. Report any loss before merging tracks, changing timing or converting formats. Reject malformed or oversized input cleanly and leave the open project untouched.

**Pass when** import → edit → export → reimport preserves the expected timed events for all three formats. Test running status, simultaneous notes, note-on with zero velocity, sustain across a cut, a tempo change, a drum track, a pitch sweep and a truncated file. Compare events and timing in an independent reader. Check that extracting an FX clip leaves the song unchanged.

**Editing and conversion targets**

Keep song tracks, channels, markers and tempo changes during import. For effects, extract a phrase or pad hit from one track. Carry active controllers into the selection and trim trailing silence. Check the root pitch before creating transposed variations.

Add a multi-track piano roll, drum grid, event list and automation lanes. Support note length, velocity, quantize strength, swing, transpose, split, merge, mute, solo, loop and per-track instrument selection. Provide a desktop software synth with a redistributable instrument bank for offline listening and WAV rendering.

Keep the source arrangement separate from the target preview. For the current tone player, offer a selected melody, an arpeggio or a hand-edited reduction. Report lost voices, instruments, controllers, pitch range, timing error and step limits by clip and node. Offer a rendered mix only on targets with verified playback. Store the conversion choice per target, include only referenced playback data in the game and show estimated package bytes.

**Pass when** a creator hears a chord and drums on desktop, previews exactly which notes survive on the tone player and can cancel without losing data. Compare the chosen reduction with the exported simulator event trace. Repeat the physical timing checks before claiming device playback.

</details>

<a id="audio-experiments"></a>
<a id="advanced-midi"></a>

<details>
<summary>Board experiments and advanced MIDI criteria</summary>

**Audio experiments**

Use PicoCalc with Pico 2 W as the first target. Compare silence, music alone and music with rapid effects in Gem Trail and a busy 3D room. Record free heap, frame times, timing drift, missed notes and package size. Keep desktop, simulator and physical results separate. Listen on the device for clicks, gaps and stuck notes.

| Creator request | First implementation to try |
| --- | --- |
| Instruments, chords, drums and envelopes | Mix the arrangement into a single loop on the desktop if SD playback passes the [physical checks](#physical-audio). Show the resulting file size and let the creator audition the exported file. |
| Adaptive music | Switch between short exploration and combat loops at a pattern boundary. Test the transition while loading a room. |
| Overlapping effects | Test one music stream and one short effect first. Where overlap fails, offer a preview of the interruption policy or a simplified arrangement. |
| Other boards | Check Cardputer and ADV separately. For buzzer targets such as POOM, offer a one-note arrangement with rests. Preserve visual gameplay cues on silent targets. |

Defer on-device live synthesis, spatial mixing and additional streams until measurements justify them on a named board. Keep MIDI authoring on the desktop. Warn before export and require an explicit choice before dropping parts from an arrangement.

**Pass when** the board profile states what was tested, the compatibility report identifies unsupported audio and both packaged examples run from a clean SD install. Repeat the checks for each additional board before claiming support.

**MPE and MIDI 2.0**

Test MIDI Polyphonic Expression (MPE) with independent bends and pressure on simultaneous notes. Add [Universal MIDI Packet and MIDI 2.0](https://midi.org/universal-midi-packet-ump-and-midi-2-0-protocol-specification) input/output, groups, high-resolution values, per-note controllers and MIDI Clip File exchange. Track capability negotiation, profiles and property exchange per backend. Show the effective connection mode and warn about precision loss when translating to MIDI 1.0.

**Pass when** two independently expressive notes survive capture, editing and playback on a compatible endpoint. Verify fallback with a MIDI 1.0 device. Publish a support table by operating system, endpoint and tested feature. Mark untested combinations explicitly.

</details>

<a id="runtime-budgets"></a>

<details>
<summary>Milestone 35 · PicoCalc performance and memory budgets</summary>

#### Throne Room playback

**28 December 2026** · Studio dev based on `8d2df3a`, King Rebuilt, PicoCalc Pico 2 W at 240 MHz, 320 × 320 heap display, MicroPython `68993f3eeb-dirty`. The [Phase 9 sample](#creator-validation) exceeded the 120 ms animation interval. Repeating the test with extra release samples on the same player (`471c3bdd58c9`) failed during a 4,800-byte sprite allocation after the movement checks. The original timing figures below come from Phase 9.

The [SD player](scene/king_device.py) now reuses up to eight frames per layer, including mirrored variants. It keeps up to ten lower background strips and can drop them for a newly visible sprite. [Regression tests](tests/check_king.py) cover eviction, independent layers, mirroring and allocation failure. The SD data digest stayed at `25ebbcafcb6f`. All 117 simulator frame comparisons matched across the opening, walking, Look around, wax pickup and inventory. All three eight-room routes passed with sampled drawing and Continue restored the wax after restart.

Run [creator_board.py](tests/creator_board.py) on a fresh [release](tests/creator_release.py) with `--only KingRebuilt --king-timing --temporary-sd --port PORT --uid SERIAL --log-backup DIRECTORY`. The [workload](tests/creator_inputs.py) measures 60 forced ticks, alternating presses and releases. A separate 30-tap sequence measures intervals between decoded events. The [SD probe](tests/king_io.py) runs after both samples. Physical scanning, panel latency, audible sound and sustained playback remain unmeasured.

| King Rebuilt · milliseconds | Phase 9 mean / p95 / max | Revised mean / median / p95 / max |
| --- | --- | --- |
| Tick and draw | 143.1 / 207.7 / 222.7 | 46.3 / 26.0 / 90.2 / 166.7 |
| Direction press | 181.8 / 211.6 / 261.7 | 73.6 / 54.6 / 127.8 / 147.5 |
| Release | Unmeasured | 54.9 / 51.2 / 89.6 / 91.8 |

**Hardware result** · Player `2327509cbff4` launched in 1.77 s with 72,336 bytes free after collection. The lowest sample after release was 1,472 bytes before explicit collection. The warm heap had 38,288 bytes free after collection. All 30 taps stepped once and released, with a longest decoded input interval of 127.1 ms. The audio object initialized and the spell requested its chime. Continue restored the wax at (25, 215). Verified removal of temporary games and saves, then restarted Picoware. No installed game or firmware changes.

**First timing pass** · A trial with seven cached frames per eight-frame candle loop needed 139 reads in 16 warm cycles. Reserving short loops during play reduced that to 50. Reads into buffers took 1.229 s of 2.795 s, with another 1.5 ms in seeks. Reserving larger clips on the title screen had prevented audio initialization. The first pass therefore reserved only visible loops of up to eight frames and 8 KiB after the title.

**Follow-up** · Add `--silent` to the King timing command to isolate movement and animation. With the audio driver disabled, the previous player needed 33 reads in 16 warm cycles, 26 for the player and seven for another actor. The revised player reserves pose buffers in rounds, replaces the least recently used pose and fetches the alternate idle pose for visible cast members. It avoids reserving the bottom strip if the initial cast and player finish above it. Uncached strips still load on demand.

An intermediate build reduced reads but failed during the wax route when a portrait needed 3,601 contiguous bytes. Portraits, icons and reward images now share the existing drawing strip. All 117 simulated frames matched the baseline. All three ending routes and Continue passed in the simulator.

| Same PicoCalc, silent · milliseconds | Previous mean / median / p95 / max | Revised mean / median / p95 / max |
| --- | --- | --- |
| Tick and draw | 40.4 / 26.2 / 82.5 / 166.8 | 32.1 / 28.3 / 54.2 / 92.3 |
| Direction press | 49.5 / 51.0 / 91.2 / 92.3 | 54.4 / 51.1 / 66.3 / 127.5 |
| Release | 44.7 / 49.7 / 56.1 / 104.6 | 37.2 / 29.4 / 53.9 / 56.5 |

**Hardware retest** · Player `f9244726185a` used 23 reads in 16 warm cycles, all for the player. Read time fell from 779 to 468 ms. Collected warm heap fell from 37,664 to 30,544 bytes, with a low sample of 688 bytes before collection. The 30-tap sequence passed and its maximum decoded input interval fell from 92.9 to 64.1 ms. The longest animation tick fit within 120 ms. The separate forced tick test still had a direction press above 120 ms and a higher mean press time. Continue restored the wax at (25, 215) after restart. Each temporary slot was removed and Picoware restarted. The installed games and firmware were unchanged.

#### Scripted workload matrix

**Initial engineering targets, 28 December 2026** · Set before the first compiled workload run. These are goals for continuous input on the 240 MHz PicoCalc. Use the same game and route for each audio mode. Record cold launch, room changes and distant jumps separately. A scripted run can test the interval between game input calls. Physical polling and display latency need separate evidence.

| Workload | Minimum active frames/s | Maximum frame | Maximum input gap | Minimum free heap after collection |
| --- | ---: | ---: | ---: | ---: |
| Gem Trail | 15 | 100 ms | 100 ms | 32,768 bytes |
| Beacon Run · Harbor | 8 | 200 ms | 200 ms | 24,576 bytes |
| LoadProbe and sensor variations | 10 | 150 ms | 150 ms | 24,576 bytes |

Require zero incorrect steps and zero missing or duplicate events. Report the lowest uncollected sample separately. Compare the first and last three post-restart medians over ten cycles, flagging losses above 1 KiB for investigation.

**Reproduce** · Use the Studio build with `mpy-cross` available. Set `ROOT` to the Picoware checkout and run from the Studio repository. The simulator writes to the isolated package directory.

```sh
studio="$PWD"
games="$(mktemp -d)"
QT_QPA_PLATFORM=offscreen build/world-tests --budgets "$games"
(
    set -e
    cd "$games"
    for package in *.zip; do unzip -q "$package" 'picoware/*'; done
    for game in GemTrail Beacon LoadProbe Sensors RoadProbe; do
        "$ROOT/builds/MicroPython/desktop/micropython" -X heapsize=768k \
            "$studio/tests/budget_sim.py" "$ROOT" "$game"
    done
)
```

For an authorized, dedicated PicoCalc connection, run `python tests/creator_board.py "$games" --budget GemTrail --temporary-sd --port PORT --uid SERIAL --log-backup DIRECTORY` with mpremote installed. Substitute one fixture name at a time. This interrupts Picoware, copies the available logs, verifies a temporary SD package, checks Back, 30 desktop updates, relaunch and Back again, removes the temporary files and restarts Picoware. Keep the printed temporary name and hashes until removal is verified.

**Method** · The [workload](tests/runtime_budget.py) times 24 press/release pairs. Rate counts one active step per pair including release time. Frame times cover the press and any injected effect. Gaps cover intervals between scripted input calls. The sensor test uses 12 pairs and reports both calls in the frame distribution. The music and effects columns measure scheduling with the speaker disabled. The effects run also starts 12 effects over music. Cold load, pickups, level changes and distant jumps are separate checks. The [simulator](tests/budget_sim.py) excludes its text assertion history from restart measurements and checks Gem Trail against 62 full redraws.

**28 December 2026** · Same PicoCalc and firmware as the Throne Room test. The first Gem Trail build (`0da0d79f7b30`) managed 3.0 steps/s, with 160.6 / 178.0 / 221.5 ms median / p95 / maximum press time. The board stopped responding as the next run began with speaker output enabled. After a power cycle the temporary files matched their hashes and were removed. The cause remains open. All comparisons below use a silent audio device.

The [tile player](scene/tile_app.py) redraws changed cells on a stable board. It repaints the board when the camera or score changes or overlays are present. The first revision reached 21.5 steps/s but still had a 110.6 ms input gap. The next revision reads the alternate frames of visible default animations while the SD file is open when heap permits.

The [3D player](scene/picocalc_app.py) used to open the SD file even when all actors already had their meshes in RAM. The first eight-prop, eight-subscription test took 1.506 s for 12 pairs, below the 10 steps/s goal. Paged meshes still read the SD file.

| Run | Steps/s | Median / p95 / max (ms) | Max gap (ms) | Low / collected (bytes) |
| --- | ---: | ---: | ---: | ---: |
| Gem Trail silent | 24.0 | 27.6 / 31.2 / 39.3 | 74.3 | 128,032 / 165,312 |
| Gem Trail music | 22.5 | 27.5 / 31.8 / 35.8 | 83.9 | 129,184 / 165,120 |
| Gem Trail music + FX | 25.5 | 26.6 / 37.9 / 94.7 | 94.7 | 128,032 / 165,040 |
| Beacon silent | 10.2 | 84.9 / 87.4 / 88.2 | 100.5 | 61,568 / 114,624 |
| Beacon music | 9.8 | 85.1 / 97.8 / 99.9 | 103.1 | 58,880 / 114,464 |
| Beacon music + FX | 9.8 | 85.9 / 98.8 / 99.4 | 103.8 | 50,800 / 114,448 |
| LoadProbe silent · 0 timers | 37.1 | 22.6 / 23.1 / 25.2 | 25.2 | 102,576 / 128,640 |
| LoadProbe silent · 4 timers | 31.3 | 22.7 / 42.8 / 53.4 | 53.4 | 106,352 / 128,480 |
| LoadProbe silent · 12 timers | 23.8 | 23.0 / 88.8 / 89.2 | 89.2 | 104,272 / 128,112 |
| LoadProbe music · 12 timers | 23.0 | 23.0 / 89.7 / 90.1 | 90.1 | 103,680 / 127,920 |
| LoadProbe music + FX · 12 timers | 22.7 | 23.8 / 90.9 / 91.1 | 90.0 | 104,048 / 127,840 |

LoadProbe exercised 136 rules, forcing ten increments per due timer every fourth press. All movement and counter checks passed. The sensor test ran six entries and six exits per row, checked counts after each pair and tested destruction and reuse. All 384 actions in the largest case arrived as expected.

| Props / subscriptions / rules per event | Steps/s | Median / p95 / max (ms) | Max gap (ms) | Low / collected (bytes) |
| --- | ---: | ---: | ---: | ---: |
| 1 / 1 / 1 | 34.4 | 12.2 / 25.5 / 26.8 | 26.8 | 124,816 / 143,024 |
| 4 / 1 / 1 | 30.2 | 18.2 / 29.1 / 31.7 | 31.7 | 107,456 / 142,512 |
| 8 / 1 / 1 | 27.0 | 14.5 / 37.2 / 44.7 | 44.7 | 104,368 / 141,792 |
| 1 / 4 / 1 | 32.4 | 12.7 / 27.2 / 30.6 | 30.6 | 114,208 / 141,920 |
| 1 / 8 / 1 | 29.0 | 17.6 / 30.6 / 33.8 | 33.8 | 113,744 / 140,400 |
| 1 / 1 / 4 | 33.5 | 12.2 / 26.1 / 27.4 | 27.4 | 122,288 / 142,608 |
| 1 / 1 / 8 | 32.2 | 12.3 / 27.6 / 30.6 | 30.6 | 118,960 / 142,096 |
| 8 / 8 / 1 | 11.8 | 31.1 / 100.5 / 106.6 | 106.6 | 95,968 / 135,552 |

| Hardware sample | Player SHA-256 prefix | Cold load (s) | Free bytes after each of 10 restarts |
| --- | --- | ---: | ---: |
| Gem Trail | `7a4a907d6d2e` | 1.188 | 165,568 |
| Beacon | `7d0cc7eab3e3` | 2.225 | 114,656 |
| LoadProbe | `f14d29be7672` | 2.006 | 128,784 |
| Sensors | `25176027ed86` | 1.966 | 143,264 |
| RoadProbe | `4704d315924b` | 2.669 | 121,872 |

Beacon reached Lookout in 529 ms and collected the key. RoadProbe jumped between slots 3, 993 and 3 of 1,003 placements in 131.0, 131.3 and 130.2 ms, with one active placement and 120,592 bytes free after collection each time. Collision and eviction checks passed.

**Native audio follow-up** · Add `--speaker` to the Gem Trail simulator or board command. The simulator exercises its audio implementation with muted output. On PicoCalc this option initializes Picoware audio before loading the test app, since the fixture has no authored sound and injects its clips after launch. The silent workload remains the default. Use a dedicated connection and stay near the board for this opt-in run given the earlier USB stall.

On the same board, player `7a4a907d6d2e` completed all 72 steps, 12 effect requests, ten restarts with 148,272 free bytes each, Back, relaunch and Back. Native tone state was active in 20 of 24 music samples and 24 of 24 music plus FX samples. Maximum input gaps were 104.6 ms during silence, 68.7 ms with music and 81.5 ms with music plus FX. The silent segment exceeded 100 ms by 4.6 ms. The hardware run verified native calls and continued gameplay. It did not measure audible output.

**Beat Foundry** · Original four-lane [five-stage timings](FOUNDRY_VALIDATION.md) showed a 136.1 ms input gap in Ignition and a missed note in Glassworks before optimizing the draw calls. The revised player sustained 28.0–28.6 drawn frames/s across both PicoCalc runs, with no scripted misses and at least 121,696 bytes free after collection.

**Status** · The original speaker-disabled matrix met the published limits. Beacon, LoadProbe and RoadProbe were measured before the resident-mesh change. Gem Trail and Sensors were retested on hardware after optimization. All five final packages passed the simulator. The native run with early initialization did not reproduce the earlier USB stall. Its cause and [physical key and speaker checks](#physical-audio) remain open.

</details>

<a id="studio-and-runtime-follow-up"></a>
<a id="runtime-stress-test"></a>

<details>
<summary>Runtime stress test and streaming limits</summary>

**Milestone 2 · Desktop checks** · With [Stream scenery](help/06-files.html#stream) set to 24, a compiled C++ export of the full city loaded 6 of 1,939 placements at spawn. The largest count across 1,681 sampled positions was 12.

**Milestone 20 · PicoCalc, Heap mode** · The compiled SD game loaded the complete layout in 11.1 seconds with radius 24 and six active placements at spawn. Large road meshes load in chunks of up to 26 triangles. Two road probes gave a surface height of 0.06. An edited building blocked movement again after eviction and a 494-byte SD save and restore. Free heap was 103,440 bytes after restore. The measured jumps took 592–1,416 ms including height checks, collision, drawing and garbage collection. These times measure transitions between distant positions.

The C++ editor places and transforms objects, imports meshes, textures and billboards, and generates the full static PicoGTA map or individual blocks. The editor supports 4,096 objects per scene. The 100-block street and building layout uses 1,939. The C++ header export requires a host game. With **Stream scenery** the generated level loads nearby meshes as the camera moves. Without it all placements load at startup. The SD app is self-contained.

**C++ header checks on Linux** · The [compiled header test](tests/stream_header.cpp) covers older helper names, camera updates, returning to a block, collision, UUID lookup, pinned targets, billboard animation, terrain chunks and the all-resident fallback. [Desktop Play](tests/world_tests.cpp) checks picking an object after slot compaction, editing it, reopening the scene and returning to the edited block.

The [editor tests](tests/studio_tests.cpp) cover Undo and Redo with a stationary player and block resume when a moved crate overlaps the player. The [MCP workflow](tests/check_mcp.py) checks authored prop numbers during Play and Pause and compares `build.header` preview, export and `play.inspect` at spawn. Both the editor and MCP require a pending graph draft to be resolved before exporting.

The city test samples both axes from −420 to 420 in steps of 21. The default fixture uses the full layout with stand-in meshes. A separate run with PicoGTA models and their exported materials gave the same active counts. These are sampled object counts. A larger radius, denser scene or additional gameplay targets can increase the load.

- Use [Check rules](help/40-studio-workflows.html#checks) to find unreachable handlers, missing references, conflicting writes and possible immediate cycles. Set a desktop breakpoint on an action number. Typed functions support up to four integer, Boolean, Item, Music or Sound FX parameters and one integer or Boolean return value.
- Use [Guard patrol](help/40-studio-workflows.html#patrol) for last-known-position pursuit followed by patrol or return home. The UI Designer arranges HUD actions and menu, inventory, dialogue and shop panels in a shared preview.
- Startup estimates include active meshes, node data, object records and loading workspace. A large graph uses a trigger index. The SD player writes compact JSON saves. Streamed City roads have a separate activation margin and walkable height triangles.

<a id="back-check"></a>

**Milestone 29 · Physical Back check · 25 December 2026**

On PicoCalc with Pico 2 W in Heap mode, Timed Gate returned from Back in 298 ms. The subsequent desktop update waited for a firmware update prompt. An unattended run could stall there even after a successful game exit. Ending a **Test Installed Game…** sequence with `back` now supplies the real desktop parent and suppresses online checks for that test session only. Normal launches, Wi-Fi settings and firmware are unchanged.

With scripted Back input on the board, Timed Gate returned in 296 and 295 ms and Cloud Run in 288 and 283 ms. Each app passed 30 desktop updates after exit, a fresh AppLoader launch, another Back and 30 more updates. The temporary packages were removed. This checks the observed prompt and return path. It does not measure a physical button press or rule out unrelated firmware stalls.

**Reproduction procedure**

1. Build with testing enabled. Run `build/world-tests <empty-output-folder>` with an existing temporary directory to export Beacon, BeaconPatch, LoadProbe and RoadProbe. The test also drives desktop Play, exports guide screenshots and checks that reordering props invalidates the slot.
2. Run `tests/beacon_sim.py` from that directory with the Picoware simulator's MicroPython executable and pass the simulator root as the script argument. Include the output folder, simulator hardware and MicroPython source directories in MICROPYPATH.
3. LoadProbe uses 136 actions, 272 graph connections and 12 simultaneous timers. The simulator adds 400 counters to increase the save size, then saves and restores them. On PicoCalc measure the free heap and frame time separately using the SD app. Down saves and Left loads the dedicated probe slot.
4. End a PicoCalc test with `back` and check for a successful relaunch and 60 desktop updates, 30 per return spaced 100 ms apart. Close the serial session and allow 15 seconds for background work before opening the next one. Check that the same board is still connected and its serial port is free. Stop the batch if any check fails.

</details>
