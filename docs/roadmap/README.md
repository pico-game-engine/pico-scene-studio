# Pico Scene Studio roadmap

**Tile games and the Honeybound workflow · 1 January 2027 · Proposed**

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

- [ ] **First change.** Extend Play Inspector and `play.input` / `play.inspect` to capture a starting scene, project revision, initial state, timed presses and releases. Save a route separately from shipped game data. Support Stop, Replay and removal of a recording.
- [ ] Replay from a clean start in desktop Play and the Picoware simulator. Compare actions, position, grounded state, camera, HP, timers and outcomes at named checkpoints. Report the first divergent input and both observed values. Keep the game clock separate from elapsed hardware time.
- [ ] Extend the existing timed-key path in `build.play` for explicitly authorized device runs. Isolate test saves, handle disconnects and verify cleanup. Keep normal Play usable without a connected device.

**Pass when** a creator can capture Enter and J jumps, deliberately shorten one hold and locate the first change in the trace. Replay a pit death and retry, both attack dodges and failures, four alternating wing hits and Continue on all three targets. Preserve the existing simulator assertions in `tests/honeybound_sim.py` as an independent check.

### M2 · Frame pacing and memory

- [ ] Extend the room profiler's timing and heap reporting to tile Play. Separate input, rules, asset reads, drawing and display transfer where measurable. Show cache misses and collection pauses, and bound the trace buffer.
- [ ] Time the full fight, including takeoff, dive, gust and recovery. Compare the same route with tracing on and off. Optimize the largest measured cost first. Check sprite caching, wing drawing and HUD redraws individually.

| Previous physical replay | Median update | p95 update |
|---|---:|---:|
| Levels 1–5, range across levels | 53–61 ms | 111–133 ms |
| Royal Apiary, 38 updates during four stomps | 83 ms | 154 ms |

These are scripted game update durations on a 240 MHz PicoCalc Pico 2 W. The fight sample excludes the separate attack checks. Establish a new full-fight baseline before judging changes.

**Proposed target** for the same stomp sequence is at most 70 ms median and 130 ms p95. Compare five warmed runs with identical inputs, firmware and audio settings. Report the full-fight results separately. Check the first five levels for regressions, compare rendered frames, and verify that free heap after collection stabilizes across repeated retry, Continue and exit cycles.

## Second release · Make level edits safe

### M3 · Package identity and checkpoints

- [ ] Give the project a stable app ID. Show the effective Games entry, filenames and save path in packaging and installation previews. Preserve the existing identity for older projects.
- [ ] Compare old and new save schemas. Classify each checkpoint as compatible, eligible for a reviewed migration, incompatible or unknown. Explain changes to levels, items, counters and flags. Keep preview read-only and require an explicit write for migration.

**Pass when** two ZIP names yield the same installed game, a compatible level-two checkpoint resumes in Glass Grotto, and a removed level or incompatible carried item leaves the original save untouched. Test interruption during migration. Reuse `build.package`, `build.install`, `scene/flow_progress.hpp` and `scene/flow_app.py`.

### M4 · Composite sprites and moving hit areas

- [ ] Extend Tile Map and Actors with a shared origin, child sprite offsets, draw order and named local hit areas. Support moving, duplicating, ungrouping and removing a use independently of its source.
- [ ] Render static decorations without consuming AI slots. Preview conversion of existing parts and references. Load old scenes unchanged until the author applies conversion.

**Pass when** the queen uses one actor, the pot uses none and the guard uses one, down from 16 total. Dragging the queen moves both wing targets while the floor stays fixed. Undo, save, reopen and replay the four-hit fight on the board within the M2 budget.

### M5 · Terrain-aware enemies and pits

- [ ] Add an opt-in ground patrol that checks support before stepping. Preview turn points when terrain changes. Keep flying and existing route behaviors independent.
- [ ] Add a pit brush that previews terrain, collision and death-zone changes together. Erasing or moving the pit updates affected references in one undoable operation.

**Pass when** moving a pit under a patrol turns the walker at the new edge, lets a flyer cross, kills a falling bear immediately and restores the level on retry. Undo restores the original terrain and routes.

## Third release · Make complex behavior easy to tune

### M6 · Visual flight and attack preview

- [ ] Extend **Fly formation** through Tile Map, Properties and the Node Editor. Show the home rectangle, destination, duration and path handles. Scrub Buzz, Plunge, Clear and Return with the matching hit areas and damage instant visible.
- [ ] Offer an active-wing highlight and an attack preview that shows the affected ground or air region. Keep the timing rules editable and expose the same values through `graph.list`, `graph.update_node` and `graph.apply`.

**Pass when** an author lowers the climb from three cells to two without editing a numeric string, previews both dodges, cancels cleanly, then applies and undoes the same edit. Replay confirms that each attack still has a safe response.

### M7 · Reusable movement and batch edits

- [ ] Extend project groups and presets with explicit linked uses, local overrides and a review of affected levels. Keep existing copied presets independent. Extend `tiles.actor` with validated batch operations.

**Pass when** one jump change reaches five courses while preserving the boss override. A bad actor reference prevents a partial batch. One Undo restores every affected level. Check saved layouts and rules-only scenes, including duplicate timer and signal names.

## Release checks

- **Editor and MCP.** Before UI work compare the closest running tool with the workspace and ribbon help. Reuse shared actions, docks, catalog, validation and draft handling. Cover exact-target context menus, keyboard access, narrow layouts, scaling, hidden drafts, stale targets, Cancel, Apply and Undo. Update `scene/command_coverage.json` and the matching offline help.
- **Runtime.** Run the full CTest suite, including gameplay parity, MCP workflows, delivery, examples and offline help. Restore the project archive and check the first frame in Play. Report desktop, simulator and physical results separately.
- **UX.** Repeat the audit tasks after each release. Record external scripts needed, time to find a mismatch, misplaced edits and failed retries. Aim to move each affected 2/5 authoring task to at least 4/5, meaning only minor friction. Have a new player try both attacks without coaching and record missed cues and landings separately from timing data.

**Scope boundary.** The current Fly formation action, six-level example and one-off device replay are the starting point. All milestone checkboxes describe future work. Convert a copy of Honeybound first and retain the original as a compatibility fixture.
