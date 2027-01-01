# Composite sprites on PicoCalc

1 January 2027 · Pico Scene Studio dev, local changes on 4601207

## What the editor does

In the original Royal Apiary scene, selecting a wing opened the foreground brush tools and selecting the body edited one of six actors. The pot used nine more. The guard occupied the final slot.

The [composite editor](../../../help/11-tile-games.html#composites) uses the Actors menu shared by Tile Map and Gameplay and the existing Tools dock. Shift + right-click, Menu and Shift+F10 target a placement without changing the erase gesture. Project Explorer opens the named placement. The ToolForm draft survives hiding and switching tabs. Apply checks the original map and pending graph edits. The map and [MCP](../../../help/51-mcp.html#composites) use the same validation, rule changes and Undo history.

- **BeeQueen** uses one actor, six sprite parts and four foreground tiles. LeftWing, RightWing and Body define seven zone rules. A one-cell drag moves all three rectangles and six flight commands. Floor triggers remain at row 8. Rebinding the saved graph preserves shared triggers and node IDs.
- **HoneyPot** shares nine streamed sprite frames across placements and uses no actor slot. **HiveGuard** keeps its existing patrol. The map has 14 free actor slots.
- **Compatibility** is explicit. The [original scene](../../../tests/fixtures/honeybound/Royal%20Apiary.picoscene) still loads with 16 actors. Grouping changes the save schema. In a same-project comparison with the earlier package, all six checkpoint definitions required review. Use [checkpoint review](../../../help/13-packaging.html#checkpoints) before updating a played copy. A separately created project has a different identity.

The [Qt and MCP regression](../../../tests/check_composites.py) checks conversion from the saved fixture, preview and invalid inputs, stale drafts, rejected scenery crops, keyboard Apply, cancellation, Undo, shared sources, archive restore, first Play frame and save/reopen at 125% scaling. The simulator rendered identical pixels for all 785 updates against the pre-conversion export. The [separate game test](../../../tests/honeybound_sim.py) checked all five courses, both attacks, four stomps, Continue and tap versus hold.

## Hardware timing

PicoCalc Pico 2 W, RP2350, 320 × 320, 240 MHz after game start. Picoware MicroPython 1.30.0-preview, firmware build 68993f3eeb-dirty. The temporary Games entry was Game_M4Trial92. The editor moved the queen, undid the edit, saved and reopened the scene before packaging.

The [M2 procedure](../m2/README.md) measured the complete game update in microseconds on the [same input route](../../../examples/Honeybound.trail.json). One instrumented warmup preceded five runs with stage probes off. Each pair below gives the median and nearest-rank p95 in milliseconds. The combined figure pools 190 stomp updates. [Individual update timings](fight.csv) are in microseconds.

| Run | Fight, ticks 491–776 | Four stomps, ticks 739–776 |
|---|---:|---:|
| 1 | 51.34 / 66.82 | 57.52 / 83.34 |
| 2 | 50.96 / 66.85 | 57.55 / 83.30 |
| 3 | 50.95 / 67.11 | 57.26 / 84.82 |
| 4 | 51.34 / 67.35 | 57.55 / 83.75 |
| 5 | 50.96 / 66.68 | 57.32 / 84.05 |
| **M4 combined** | **50.97 / 66.99** | **57.49 / 83.42** |
| M2 combined | 51.33 / 66.86 | 58.09 / 84.49 |

All five runs met the 70 ms median and 130 ms p95 stomp budget. The slowest individual fight update took 141.28 ms. Performance is close to M2. The main gain is the 14 recovered actor slots. During the instrumented attack cycle the draw averaged 48.92 ms, including 23.30 ms of platform drawing and 9.69 ms of flight drawing. The stomp window needed no additional sprite reads from SD.

The five warmed runs each reached a low of 39,456 free bytes at sampled checkpoints and returned to 101,120 free bytes after stop and collection with the module imported. Scripted keys exercised both attacks and the four alternating hits. QueenHP reached 3, 2, 1 and 0, followed by a win and successful Continue. This measures a scripted route. A new player's ability to read the warnings and land the jumps remains untested.

## Physical replay and cleanup

After timing, Studio MCP verified the temporary module and data file, then ran the same 153 steps through `build.play` with tracing off. The board matched all 35 desktop checks in 785 updates, including Continue. Replay reported 50,863 ms elapsed for 63,620 ms of scripted game time. Studio confirmed cleanup. Both temporary SD files were removed after digest checks. The original Honeybound module, data and save matched their starting SHA-256 digests. The board was reset after testing. Firmware was unchanged. Rebuilding the same trial project with the final editor reproduced both tested files byte for byte.

| Trial file | SHA-256 |
|---|---|
| Game_M4Trial92.mpy | `de97be59b803f80e8f70379095030af410cebf4ac7471b24d326009d433f8ac2` |
| Game_M4Trial92.dat | `5f6a74f30272205b33f4cf2b68fe6d6e4c85ed068e23aceda0f6f8b4cac361e4` |

## Workflow review

The composite authoring task now rates **4/5** in this implementation review. The previous manual assembly and coordinate repair can be done in Studio without an external script. Each source still needs individual part selection during conversion, and hit areas link to matching map rectangles in the Node Editor. Ungrouping requires enough free slots and walkable cells. The rating is an engineering assessment. The automated test harness measures correctness and frame time, with no human discovery-time measurement.
