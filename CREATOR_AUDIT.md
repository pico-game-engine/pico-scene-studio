# Creator workflow review · 28 December 2026

**Authoring follow-up** · [Beatmap](help/66-beat-foundry.html) now opens from the empty Rhythm canvas, the existing toolbar and the dashboard. The grid previews linked notes and opens the corresponding Start or Shift arrangement in Audio Studio. MIDI mapping is under Advanced. The existing dock, graph commands and Game Flow checkpoint route handle drafts, music changes and Continue. All five example stages report zero Problems in the automated check. The next step is the mixed-level [walkthrough](tests/creator_walkthrough.md) with a new creator.

**Original finding** · A working rhythm example opened with five warnings, described its level as a gem map and wrote checkpoints the player could not select. A new creator following those clues could spend their first session repairing working rules.

**Follow-up** · The [seven-lane update](FOUNDRY_VALIDATION.md) moved Apply and Cancel to the top of the existing Beatmap dock and added rhythm-specific package instructions. The observations below describe the earlier build.

## What was checked

The working tree based on `d5eba73` includes the in-progress recovery and rhythm changes. On Linux, nine disposable profiles ran the Qt editor using its offscreen platform, UI controls and screen captures. The sample covered an empty Rhythm Game, Beat Foundry, Beacon Run, Gem Trail, the King rebuild, Moon Vault, Arena and Village. Beat Foundry was also opened at 150% scaling. The default logical window was 1320 × 700. All eight projects were queried through `studio.problems` and `build.check`. The command list contained 158 entries per profile. Availability depends on the active scene.

This was a review of creator tasks across the editor. It did not put a first-time participant in front of every command. Evidence from scripted checks and findings from reading code are distinguished below.

| Task | What worked | What to keep checking |
| --- | --- | --- |
| Start, add a level and switch game types | A blank rhythm project opened without demo art. The [project test](tests/check_foundry.py) added a 3D room and an empty rhythm level, then reopened the original chart. | The New level picker supports four types. Dashboard descriptions omit rhythm. |
| Place content and inspect it | The adventure opens with its room, object interactions and actions side by side. Gem Trail shows its brushes and gem count. The 3D examples open with the object list, transform tools and viewport together. | Check whether a newcomer can discover the other views, place a pickup and see its trigger without coaching. |
| Draw, animate and add sound | Sprite Animator, Audio Studio and MIDI are available in the command list across these scene types. The audio and editor tool suites passed. | Run a single task that draws a frame, assigns it, attaches a sound and checks both in Play. Command availability alone cannot demonstrate discoverability. |
| Connect logic and diagnose failures | Graph, subgraph and gameplay parity checks passed. Seven initial scenes had zero reported issues. | The eighth, Beat Foundry, reports five false positives. Check actual event sources in mixed projects. |
| Preview, revise and recover | Blank Play, MIDI import preview, invalid note rejection, Undo, a playable note and scene persistence passed. Recovery, project integrity, ribbon and dock tests passed. | Check one interrupted edit across tools, reopening the original draft at both scales. |
| Share and play | The rebuilt King and example suites passed. The [device run](FOUNDRY_VALIDATION.md) used the exported Beat Foundry module and data. | Compare package instructions and actual controls, then check for a way to resume after restarting. |

## Next development order

### 1. Make diagnostics and play instructions match the game

1. Open a copy of Beat Foundry and inspect **Problems** on Ignition. The five handlers are Perfect, Good, Combo, Clear and Broken. The [checker](scene/graph_checks.hpp) knows about tile contacts but misses signals emitted by the [rhythm player](scene/beat_player.py). Include the rhythm event vocabulary in graph analysis, including Miss and conditional Shift. Check every stage through Problems and `studio.problems`. Keep warning on an invented signal and on a rhythm-only signal in an ordinary tile level.
2. Open **Project Dashboard** on the blank preset and the example. Both use a tile label and a gem count. The blank project's Victory condition step overlooks the built-in accuracy target. [Dashboard logic](scene/editor_dashboard.hpp) and `tiles.inspect` should describe the same stage, note count, timing and goal. Retain the empty preset and the existing tile tools for Gem Trail. Check a project that changes scene type twice.
3. Export the example and read README.txt. It tells players to move in a tile level. Use actual lane order, timing, holds, pairs and Center to continue. Test a mixed export that needs both sets of controls.
4. The [example flow](scene/rhythm.cpp) sets five checkpoints. Its menu has Start shift, How to play and Exit. [Continue](scene/flow_app.py) needs a designated resume choice. Offer a compatible Continue route, keep a fresh start, and test missing, valid and obsolete saves after a full restart. Verify the currently installed save before changing the flow schema.

### 2. Make the first playable edit easy to find

1. Start an empty Rhythm Game. The empty canvas and Tile Map tab leave Beatmap… as the main clue. Give the empty workspace an editor-only route to the grid. Reuse the existing action in the ribbon, dashboard, search and keyboard paths. Keep saved data and the first frame of Play empty.
2. At 150% scaling the [Beatmap tool](scene/beatmap.cpp) shows the grid and loop controls. Apply and Cancel sit below the MIDI controls outside the first view. Keep the draft actions visible, put optional mapping details under Advanced and provide a direct route to the Start music clip. Preserve the existing grid, right-click erase, keyboard navigation and shared draft validation. Do not insert a rule when opening the tool.
3. Check preview, hide, switch, reopen, cancel, stale target and Undo on a narrow dock and at 100% and 150%. Mirror each edit with `tiles.edit`, `tiles.inspect` and the existing graph and audio operations. Recheck mixed-level shortcuts, sprite editing and the offline guide.

### 3. Verify independent creation and device delivery

Use the [walkthrough](tests/creator_walkthrough.md) on default and customized layouts. Add a seventh task to make a short playable rhythm stage, include it between two different level types, export, and resume it. Record the first wrong turn, prompts, elapsed time and retest. Check physical keys, audible sync and hardware MIDI separately. Keep the existing roadmap IDs and close them only with the corresponding evidence.
