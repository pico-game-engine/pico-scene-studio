# Honeybound on PicoCalc · M2 performance review

1 January 2027 · Pico Scene Studio dev · Local changes on 4601207

**Both targets passed in all five warmed runs.** Across the four stomps, median update time fell 32% and p95 fell 48%. The main saving came from painting the map and moving wings. The largest remaining delay in the fight was 158 ms. Level entry took 42–95 ms longer because the player now loads some poses and sound effects after the first display swap.

## Device and measurement

- PicoCalc with Pico 2 W, RP2350, 320 × 320, 240 MHz during play. Picoware MicroPython 1.30.0-preview, firmware build 68993f3eeb-dirty dated 2027-01-01. Audio volume 100 for both builds. Same board, card, firmware and game data throughout. No firmware changes.
- [Honeybound project route](../../../examples/Honeybound.trail.json) with 153 steps, 785 updates, 35 checkpoints and 63,620 ms of scripted game time. Enter, J, held directions and releases run on a virtual game clock. Save and Continue use temporary RAM slots. These timings do not measure key scanning, real SD save writes, human input latency or sustained display FPS.
- One instrumented warmup per build, followed by five runs with stage probes removed. The baseline ran first. For each run, capture microseconds immediately around each exported `game.run(vm, event)` using `ticks_us` and `ticks_diff`. Store the durations in a fixed array. Log outside the measured region. Collect and sample heap at checkpoints. Stop and collect after each route, then restart in the same interpreter. Exclude an earlier interrupted attempt.
- Pool the five runs per build. Use the middle value or mean of the middle pair for median, and sorted sample number ⌈0.95 × N⌉ for p95. Tick numbers below start at 1. Each level excludes its entry update and menu navigation. The fight covers all attacks and the four hits, from the first update after loading through victory. The sum of **all** 785 update times, including loads and menus, fell from 58.09 to 49.49 seconds at the median.

## Hardware results

All durations are milliseconds per update. Each pair is median / p95.

| Segment | Ticks per run | Baseline | M2 |
|---|---:|---:|---:|
| Clover Hollow through pit death | 2–65 | 56.46 / 118.46 | 55.16 / 76.33 |
| Clover Hollow retry | 68–130 | 60.42 / 130.58 | 60.41 / 109.93 |
| Glass Grotto | 133–204 | 52.26 / 108.39 | 52.49 / 104.63 |
| Lantern Marsh | 207–287 | 53.63 / 109.87 | 53.57 / 75.55 |
| Frostspire | 290–382 | 54.05 / 109.01 | 53.63 / 107.49 |
| Cinder Crown | 385–488 | 53.18 / 110.88 | 53.12 / 105.13 |
| **Royal Apiary full fight** | **491–776** | **77.03 / 121.76** | **51.33 / 66.86** |
| Attack cycles | 491–738 | 75.59 / 119.47 | 50.47 / 65.77 |
| **Four stomps** | **739–776** | **84.89 / 163.02** | **58.09 / 84.49** |

All five course p95s improved. Glass Grotto's median rose 0.23 ms. Worst individual updates rose from 129.46 to 132.62 ms in Glass Grotto and 130.96 to 136.17 ms in Frostspire. The median Royal Apiary entry took 986.67 ms versus 911.55 ms. Continue took 1,022.64 ms versus 947.44 ms.

| Run | Baseline fight | M2 fight | Baseline stomps | M2 stomps |
|---|---:|---:|---:|---:|
| 1 | 76.62 / 121.39 | 51.07 / 66.37 | 84.60 / 163.09 | 57.87 / 85.27 |
| 2 | 76.63 / 121.76 | 51.41 / 66.66 | 84.95 / 164.73 | 58.27 / 84.49 |
| 3 | 77.43 / 121.31 | 51.35 / 66.86 | 84.74 / 163.25 | 57.81 / 85.06 |
| 4 | 76.55 / 121.80 | 51.43 / 67.74 | 84.68 / 164.44 | 58.50 / 84.67 |
| 5 | 77.43 / 121.37 | 51.31 / 67.60 | 84.91 / 163.02 | 57.70 / 86.18 |

Each attack window includes the preceding recovery, windup and attack to the named checkpoint. The final window includes recovery to the exposed wing. These timings do not isolate individual animation poses.

| Window | Ticks | Baseline | M2 |
|---|---:|---:|---:|
| Takeoff and first sting hit | 491–518 | 76.26 / 121.39 | 51.28 / 65.77 |
| Gust dodge | 519–572 | 72.91 / 90.99 | 48.74 / 64.96 |
| Sting dive dodge | 573–624 | 76.68 / 119.14 | 49.94 / 68.47 |
| Gust hit | 625–678 | 74.83 / 127.85 | 50.46 / 65.16 |
| Final sting and recovery | 679–738 | 77.51 / 120.68 | 51.52 / 65.72 |

## What changed

During the instrumented warmup, these were **inclusive** mean milliseconds per attack update over ticks 491–738. Child costs appear inside their parents. Do not add the rows.

| Function | Baseline | M2 |
|---|---:|---:|
| Entire draw | 72.38 | 48.82 |
| Platform painting, including flight | 46.82 | 23.46 |
| Flight and wings | 16.01 | 10.60 |
| HUD | 2.44 | 2.32 |
| Sprite lookup including reads | 2.31 | 1.91 |
| Rules | 3.85 | 0.54 |

- Cache positions for small, fully visible static backgrounds using existing tile buffers. Skip maps with walls or pickups. Preserve clipping, scrolling, low-memory and missing-buffer fallbacks. Clear the cache when the level or tile size changes.
- Reuse the nine pixel boundaries for an eight-pixel sprite. Fill interior spans directly and clip edge spans. Reuse the wing displacement for adjacent spans with the same midpoint. Avoid a temporary tuple at every cache search step.
- Warm up to eight short sound records and selected poses on crowded maps after the first swap. Keep a heap margin and cap the frame cache at 32 entries. Both warmups recorded two sprite reads during attacks and two during stomps. Both ended with 29 cached frames. The speedup cannot be attributed to fewer sprite misses. Keep the existing HUD redraw.

## Heap and teardown

Free bytes after an explicit checkpoint collection were identical at each listed point across the five measured runs for each build. Exit follows `stop` with the game module still imported. The M2 module is 950 bytes larger on disk. It leaves 944 fewer free heap bytes after exit in this harness. The runs show no accumulating loss over five repeats. They do not prove a bound for a longer session or another project.

| Checkpoint | Baseline bytes | M2 bytes |
|---|---:|---:|
| Pit death | 70,080 | 69,008 |
| Retry | 74,512 | 70,080 |
| Queen awake | 44,144 | 42,080 |
| Lowest checkpoint, wings 2 and 3 | 40,592 | 39,504 |
| Wing 4 | 40,640 | 39,552 |
| Continue | 44,208 | 42,144 |
| Exit | 103,328 | 102,384 |

## Editor workflow and trace overhead

1. Open a Honeybound example copy. Choose **View → Play Inspector → Project route → Honeybound**. Tick **Trace** and click **Desktop** for logic timing. Click **Simulator** for the exported player. For a matching installed copy, supply the port and use **PicoCalc**. Check the preview and confirm the restart. Clear **Trace** to repeat without instrumentation.
2. With MCP, pass the current revision, `route: {"example":"honeybound"}`, target and `trace: true` to `build.play`. Device runs require the port and explicit device access. Confirm with the same inputs and both returned digests. Check `difference`, `stats.cleanup` and `route.checkpoints`. A changed trace setting requires a new preview.
3. Read the [Play Inspector report](../../../help/images/tile-profile.png) or inspect `profile.updateUs`, `profile.intervals` and `profile.blocks`. For the full fight use the zero-based slice `[490:776]`, for stomps use `[738:776]`. The temporary stage probes exclude nested measured work. The player keeps up to 24 durations before sending a block. The host accepts up to 1,500 ticks. Separate checkpoint collections, serialization and output are outside the timed updates.
4. For interactive profiling, connect **Game starts** to **Performance profiler** set to **on**. The existing room profiler supplies the action, graph validation and Undo. Inspect tile Play with the same dock or `play.inspect` → `tile.profile`. Use `graph.list` and `graph.apply` to preview and apply the rule. The exported live overlay reports frame intervals and heap. The temporary route trace works independently and requires no graph change.

The tile controls use the existing Play Inspector and Construction Kit. The route draft and checkbox survive hiding and reopening the dock. Verified keyboard toggling with Space in the running Qt editor at 150% scaling, route comparison at 125%, simulator results, graph preview, Apply, Undo and rejection of a changed preview. No new workspace, ribbon command or canvas gesture was required.

### Physical replay through Studio MCP

Both runs returned the same 35 checkpoint states and confirmed cleanup. Trace off took 50.744 s elapsed. Trace on took 54.719 s (+7.8%) for the same 63.620 s of game time. This is a separate pair of replays. The timings above come from the five warmed runs with only the outer update timer.

- With Trace on, the full fight measured 52.33 / 72.07 ms and stomps measured 60.58 / 141.65 ms. **The traced stomp p95 exceeds the 130 ms target.** Use Trace to locate costs and switch it off for gameplay measurements. The short window is sensitive to individual reads and collections.
- Across all 785 updates, stage means in ms were input 0.27, rules 1.70, sprite reads 1.92, audio reads 0.01, general drawing 3.18, platform 23.89, flight 3.65, HUD 0.96, swap 20.21 and explicit GC 0.69. Swap times the display call. It does not measure panel scanout. Some work such as flow control and audio playback falls outside these stages.
- 53 blocks, 157 frame reads including preloading, 47 explicit game collections, longest 12.484 ms. Implicit collections cannot be isolated. The lowest pre-collection sample was **1,248 bytes** during the sting dodge. The lowest post-collection checkpoint was **38,256 bytes**. This transient pressure warrants checking again before increasing cache sizes or adding boss art.

## Verification and identity

The independent simulator test cleared five courses, checked the attacks, reduced Queen HP through 3, 2, 1, 0 and verified retry, Continue and jump heights. SHA-256 hashes of all 785 simulator framebuffers agreed between builds. This checks rendered pixels in the simulator. The device checks cover update timing, memory and game state, without a physical display capture or audio recording. All 39 CTest tests passed. The offline guide check covered 67 articles, 862 links and 244 images.

Studio packaged the game and a temporary copy with matching player and data hashes. The temporary device files were removed after the runs. Re-reading the installed Honeybound player, game data and original progress confirmed their SHA-256 digests were unchanged. The optimized package remains separate from the installed game.

| File | SHA-256 |
|---|---|
| Baseline player | `848456607746fd63ac4daffce5eb7d599fb76b412e30ccf4756495aee4237964` |
| M2 player | `b41af26316803e2425fae25e70f4e04f427c4c774852549e2034e195e33eca8a` |
| Both game data files | `afb7d86ec970ca9b1692d83d33a43f7f9ffe9390a9f4b22eca4c12ca4152038e` |
