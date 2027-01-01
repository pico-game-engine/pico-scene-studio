# Ground patrols and pits in Clover Hollow

1 January 2027 · Pico Scene Studio dev, local changes on 4601207

## Workflow review

The original Clover Hollow drew a path between columns 9 and 13 for Bumble1. A separate rule failed the level on entering row 9. A designer moving the gap had to keep the painted floor, collision and patrol points aligned.

I compared the running Tile Map brushes, Actors form and Draw patrol preview with the [workspace](../../../help/15-workspace.html), [Tile Map](../../../help/11-tile-games.html#pits) and [ribbon controls](../../../help/42-ribbon.html). The Pit brush uses the existing draft stroke, brush pie, ribbon key tips and Undo. The numeric editor uses the Tools dock. Ground patrol uses the actor form and its small map, with read-only turn points instead of drawn waypoints. [MCP](../../../help/51-mcp.html#tile-pits) previews the same changes with `tiles.actor` and `tiles.edit`.

| Task | Engineering rating | Remaining friction |
|---|---:|---|
| Move a gap under a patrol | 4/5 | Dragging updates the floor, collision, death zone and turns together. The strip is one row high. |
| Convert an old course | 4/5 | Changing the actor and adopting a gap are separate edits. Adoption needs matching floor tiles on both sides. |
| Review and undo an edit | 4/5 | A changed map blocks a stale draft. The designer must cancel and reopen it. |

No script is needed to author the edit. The automated checks use a separate game copy to force a pit death and compare the walker with a flyer. They found no misplaced edits or failed in-game retries in the completed runs. The full route had no mismatch to time. These scores are an engineering review. First-time player reactions to the queen’s attacks and landing cues remain unmeasured.

## Reproduction and evidence

1. Open a copy of Honeybound. Bumble1 now follows ground from 8 to 13. Bumble2 still uses its authored route. The [old scene](../../../tests/fixtures/honeybound/main.picoscene) loads with both routes, and the conversion test checks that opening and previewing leave it untouched.
2. Drag the gap at (14, 9) two columns left. The new right turn is 11. The original full-width death strip stays in place. Cutting a separate gap at (6, 8) creates a local trigger. Moving it to (22, 7) preserves node IDs. Removing it restores all 34 original nodes.
3. In the trial copy set both enemies to one step per move and put Bumble2 at (10, 7) on horizontal patrol. The walker turns at 8 and 11. The flyer passes through columns 12, 13 and 14. The bear fails on the first update at (12, 9). Enter restores the player at (1, 8), the enemies at (11, 8) and (10, 7), and the relocated gap.

The [Qt and MCP test](../../../tests/check_tile_terrain.py) covers gestures, keyboard Apply, cancellation, hidden and stale drafts, invalid destinations, graph identity, Undo, archive restoration, first Play frame and the [exported trial](../../../tests/honeybound_sim.py). The [desktop runtime test](../../../tests/world_tests.cpp) checks mixed-layer restoration, overlapping moves and rejection of an unsupported saved position.

The trial passed in the Picoware simulator and on a physical PicoCalc Pico 2 W at 240 MHz running MicroPython 1.30.0-preview, firmware 68993f3eeb-dirty. The [six-level route](../../../examples/Honeybound.trail.json) for the bundled example matched the desktop reference at all 35 checkpoints on both targets. The replay covers 63.62 seconds of game time. It does not measure real-time frame pacing.

The first USB connection required a board reset. The first run after reset exposed a missing J-key import in the temporary test harness. After fixing the harness, both board runs completed. Each temporary Games entry was removed and the installed Honeybound module, data and save were verified against their original hashes.
