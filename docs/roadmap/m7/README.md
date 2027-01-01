# Reusable movement and actor batches

1 January 2027 · Pico Scene Studio dev, local changes on 4601207

## Workflow review

I checked Save Group, the Node Library, Shared clips and Undo history in the running editor against the [workspace](../../../help/15-workspace.html), [ribbon](../../../help/42-ribbon.html) and [node shortcut](../../../help/23-node-editor.html#shortcuts) guides. Shared clips already demonstrated how to preview edits to saved levels in Tools. The existing group insertion command already gives each copy private timers and signals. The new workflow reuses both patterns.

1. In a saved Honeybound copy, open [Share Scene Rules](../../../help/11-tile-games.html#movement). Select the Clover Hollow jump and match the other five levels. Keep Royal Apiary local.
2. Update the group from 14 to 15. Review shows five changes and one unchanged override. One Undo restores the previous manifest and five scenes. Redo repeats the edit.
3. In [Batch edit actors](../../../help/11-tile-games.html#batch-actors), set Bumble1 and Ember1 to 6 damage. The review shows 11 → 6 and 15 → 6. Replacing Ember1 with a missing name rejects the entire batch.

The entry points in Project, both Actors menus, the node’s Properties and context menu, and the Node Library share the same review. Existing 3D publishing, ordinary preset insertion, personal copies, map erase and actor shortcuts keep their previous behavior. Ordinary actor batches exclude composites, which retain their separate placement and source commands.

## Engineering assessment

| Task | Rating | Remaining friction |
|---|---:|---|
| Tune the same action across courses | 4/5 | Matching fills unique action and trigger pairs. Ambiguous levels still need a manual choice. |
| Keep the boss independent | 4/5 | The review marks the local value. A manual change outside the tool needs an explicit override, reset or unlink. |
| Reuse a group | 4/5 | Each link controls one movement parameter. Other actions in an inserted group remain local. |
| Edit several actors | 4/5 | Queue each actor once. Route, radius and pixel details still use Advanced JSON. |

No external scripts are needed to author these edits. The [automated workflow](../../../tests/check_tile_project.py) uses the [same commands through MCP](../../../help/51-mcp.html#linked-movement). It checks the narrow 870 × 620 layout at 125% scale, hidden drafts, cancellation, stale input, rules-only and saved scenes, isolated timer and signal names, archive restoration and Play. Wide captures use 1320 × 890. Native Qt tests cover the unselected preset and Shift+F10. The normal history panel also goes through the file checks. Undo stops if a saved target or its recovery copy has changed. History is session-local and resets on opening another scene.

During development, menu ordering displaced existing actor commands. Putting the project commands at the end restored the prior positions. A last-actor removal also exposed an invalid empty actor list on reload. The regression test now adds and removes the only actor. The final workflow had no misplaced edits or unplanned retries. The intentionally missing actor was identified on the first preview, before any write. No first-time player study was conducted, so missed attack cues and missed landings remain unmeasured.

## Edited-copy replay

The bundled example stayed independent. A temporary copy used Jump 15 in the first five courses and Jump 14 in Royal Apiary. The [recorded route](../../../examples/Honeybound.trail.json) covers 153 steps, 785 ticks and 63,620 ms of game time. The edited course route reached the boss, reduced queen health from 4 to 0, returned to the title and continued in Royal Apiary.

| Target | Checkpoints | Elapsed time |
|---|---:|---:|
| Desktop Play | 35 reference states | 9 ms |
| Picoware simulator | 35 matched | 31,264 ms |
| PicoCalc Pico 2 W | 35 matched | 50,750 ms |

The board ran MicroPython 1.30.0-preview, build 68993f3eeb-dirty. The scripted replay used an isolated game ID and in-memory saves. The temporary module and data were removed and the original game and save hashes were unchanged. Re-exporting the same project with the final linking logic produced byte-identical module and data files. These elapsed times measure scripted playback. They do not measure display frame rate or physical keyboard response.
