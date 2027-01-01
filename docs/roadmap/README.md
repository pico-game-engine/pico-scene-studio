# Pico Scene Studio roadmap

**Tile games and the Honeybound workflow · 1 January 2027 · M1–M7 implemented**

The goal is to build, tune and update a game like Honeybound inside Studio without writing a separate replay harness, assembling a boss from 15 actors or manually repairing a checkpoint. Use Honeybound as the regression example. Keep New Game presets and newly added levels empty.

**Start with one repeatable jump.** Record a short and a held jump in Clover Hollow, replay them in Studio and the exported player, and show the first difference. Extend that same route to Royal Apiary before optimizing the renderer.

## Delivery order

The audit ranks user impact. The order below also accounts for dependencies. The compatibility preview starts early so later changes to saved actors and rules can be tested safely. Each row is a separately testable milestone. The estimates describe relative effort, with no release dates assumed.

| Milestone | Outcome | Audit priority | Depends on | Effort |
|---|---|---:|---|---|
| M1 | Record, replay and compare tile gameplay | 1 | Existing Play tools | Large |
| M2 | Find and reduce slow frames on PicoCalc | 1 | M1 | Medium |
| M3 | Keep app identity stable and preview save compatibility | 5 | Can start alongside M1 | Medium |
| M4 | Build a composite character with attached hit areas | 2 | M1 and M3, benchmark against M2 | Large |
| M5 | Paint pits and ground-aware patrols | 3 | M1, M3 before saving new behavior | Medium |
| M6 | Preview flight paths, attacks and vulnerable areas | 4 | M4 | Medium |
| M7 | Share movement rules and edit actors in batches | 6 | M3–M5 | Large |

## First release · Reproduce and measure

### M1 · Replay in Play Inspector

**Complete.** The [Play Inspector guide](../../help/05-play.html#project-route) covers recording, named checkpoints, comparisons and isolated test saves. The [Honeybound route](../../examples/Honeybound.trail.json) runs 785 ticks over 63,620 ms of game time. Desktop Play, the Picoware simulator and a PicoCalc Pico 2 W agreed at all 35 checkpoints. The device reported the original Game Flow save unchanged.

- [x] **First change.** Extend Play Inspector and `play.input` / `play.inspect` to capture a starting scene, project revision, initial state, timed presses and releases. Save a route separately from shipped game data. Support Stop, Replay and removal of a recording.
- [x] Replay from a clean start in desktop Play and the Picoware simulator. Compare actions, position, grounded state, camera, HP, timers and outcomes at named checkpoints. Report the first divergent input and both observed values. Keep the game clock separate from elapsed hardware time.
- [x] Extend the existing timed-key path in `build.play` for explicitly authorized device runs. Isolate test saves, handle disconnects and verify cleanup. Keep normal Play usable without a connected device.

**Pass when** a creator can capture Enter and J jumps, deliberately shorten one hold and locate the first change in the trace. Replay a pit death and retry, both attack dodges and failures, four alternating wing hits and Continue on all three targets. Preserve the existing simulator assertions in `tests/honeybound_sim.py` as an independent check.

### M2 · Frame pacing and memory

- [x] Extend the room profiler's timing and heap reporting to tile Play. Separate input, rules, asset reads, drawing and display transfer where measurable. Show cache misses and collection pauses, and bound the trace buffer.
- [x] Time the full fight, including takeoff, dive, gust and recovery. Compare the same route with tracing on and off. Optimize the largest measured cost first. Check sprite caching, wing drawing and HUD redraws individually.

**Verified on PicoCalc Pico 2 W at 240 MHz.** All five warmed runs met the stomp target of 70 ms median and 130 ms p95 with stage tracing off. The optimized player spends longer loading levels. See the [M2 performance review](m2/README.md) for per-level results, heap after retry and exit, trace overhead and visual checks.

| Scripted updates | Baseline median / p95 | M2 median / p95 |
|---|---:|---:|
| Full Royal Apiary fight, 286 updates per run | 77.03 / 121.76 ms | 51.33 / 66.86 ms |
| Four stomps, 38 updates per run | 84.89 / 163.02 ms | 58.09 / 84.49 ms |

## Second release · Make level edits safe

### M3 · Package identity and checkpoints

- [x] Give the project a stable app ID. Show the effective Games entry, filenames and save path in packaging and installation previews. Preserve the existing identity for older projects.
- [x] Compare old and new save schemas. Classify each checkpoint as compatible, eligible for a reviewed migration, incompatible or unknown. Explain changes to levels, items, counters and flags. Keep preview read-only and require an explicit write for migration.

**Verified in Studio, MCP and the Picoware simulator.** Two differently named ZIPs produced the same player, data and SD paths. Both a compatible checkpoint and a reviewed copy resumed in Glass Grotto. A removed level, missing carried item, changed preview and interrupted write left the original file intact. The original Honeybound project retained its Games entry, data bytes and Game Flow version ID.

[Review checkpoints in Build Output](../../help/13-packaging.html#checkpoints) compares the earlier ZIP with the open project. The tool writes only to a new local file. Older packages without schema metadata require the matching project or an already compatible save. [The regression test](../../tests/check_checkpoints.py) covers the editor controls, MCP, exported player and interrupted migration.

### M4 · Composite sprites and moving hit areas

- [x] Extend Tile Map and Actors with a shared origin, child sprite offsets, draw order and named local hit areas. Support moving, duplicating, ungrouping and removing a use independently of its source.
- [x] Render static decorations without consuming AI slots. Preview conversion of existing parts and references. Load old scenes unchanged until the author applies conversion.

**Verified on PicoCalc Pico 2 W at 240 MHz.** All five runs passed the stomp budget. Combined median was 57.49 ms and p95 was 83.42 ms. The device matched all 35 route checks. See the [editor review and timing data](m4/README.md) and [composite editing guide](../../help/11-tile-games.html#composites).

**Pass when** the queen uses one actor, the pot uses none and the guard uses one, down from 16 total. Dragging the queen moves both wing targets while the floor stays fixed. Undo, save, reopen and replay the four-hit fight on the board within the M2 budget.

### M5 · Terrain-aware enemies and pits

- [x] Add an opt-in ground patrol that checks support before stepping. Preview turn points when terrain changes. Keep flying and existing route behaviors independent.
- [x] Add a pit brush that previews terrain, collision and death-zone changes together. Erasing or moving the pit updates affected references in one undoable operation.

**Verified in Studio, the Picoware simulator and on PicoCalc Pico 2 W.** The new edge moved Bumble1’s right turn from column 13 to 11. The flyer crossed both open cells. The bear failed on entry and retry restored the moved gap. Both exported players matched all 35 route checks. See the [M5 workflow review](m5/README.md) and [pit editing guide](../../help/11-tile-games.html#pits).

**Pass when** moving a pit under a patrol turns the walker at the new edge, lets a flyer cross, kills a falling bear immediately and restores the level on retry. Undo restores the original terrain and routes.

## Third release · Make complex behavior easy to tune

### M6 · Visual flight and attack preview

- [x] Extend **Fly formation** through Tile Map, Properties and the Node Editor. Show the home rectangle, destination, duration and path handles. Scrub Buzz, Plunge, Clear and Return with the matching hit areas and damage instant visible.
- [x] Offer an active-wing highlight and an attack preview that shows the affected ground or air region. Keep the timing rules editable and expose the same values through `graph.list`, `graph.update_node` and `graph.apply`.

**Verified with the two-cell climb in a copy.** Desktop Play, simulator and physical PicoCalc agreed at all 35 checkpoints. Both safe responses avoided damage and both exposed positions cost 18 health. See the [M6 review and health readings](m6/README.md) and [Edit flight guide](../../help/37-game-mechanics.html#flight).

**Pass when** an author lowers the climb from three cells to two without editing a numeric string, previews both dodges, cancels cleanly, then applies and undoes the same edit. Replay confirms that each attack still has a safe response.

### M7 · Reusable movement and batch edits

- [x] Extend project groups and presets with explicit linked uses, local overrides and a review of affected levels. Keep existing copied presets independent. Extend `tiles.actor` with validated batch operations.

**Pass when** one jump change reaches five courses while preserving the boss override. A bad actor reference prevents a partial batch. One Undo restores every affected level. Check saved layouts and rules-only scenes, including duplicate timer and signal names.

**Verified on an edited copy.** One shared Jump change reached five courses and kept Royal Apiary at 14. Undo restored the saved files. A missing actor blocked the entire batch. Desktop Play, simulator and PicoCalc agreed at all 35 checkpoints. See the [M7 workflow review](m7/README.md) and [guide to shared movement](../../help/11-tile-games.html#movement).

## Release checks

- **Editor and MCP.** Before UI work compare the closest running tool with the workspace and ribbon help. Reuse shared actions, docks, catalog, validation and draft handling. Cover exact-target context menus, keyboard access, narrow layouts, scaling, hidden drafts, stale targets, Cancel, Apply and Undo. Update `scene/command_coverage.json` and the matching offline help.
- **Runtime.** Run the full CTest suite, including gameplay parity, MCP workflows, delivery, examples and offline help. Restore the project archive and check the first frame in Play. Report desktop, simulator and physical results separately.
- **UX.** Repeat the audit tasks after each release. Record external scripts needed, time to find a mismatch, misplaced edits and failed retries. Aim to move each affected 2/5 authoring task to at least 4/5, meaning only minor friction. Have a new player try both attacks without coaching and record missed cues and landings separately from timing data.

**Scope boundary.** The current Fly formation action, six-level example and one-off device replay are the starting point. Unchecked items describe future work. Convert a copy of Honeybound first and retain the original as a compatibility fixture.
