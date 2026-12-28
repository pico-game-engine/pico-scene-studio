# Beat Foundry · input, timing and MIDI validation

28 December 2026 · [Roadmap](ROADMAP.md) · [Creator review](CREATOR_AUDIT.md)

## Relay mixed route

[Relay](help/62-mixed-gameplay.html) inserts a seven-lane rhythm stage into a Moon Vault copy. Run `python3 tests/check_relay.py build/pico-scene-studio OUTPUT` with a fresh output directory and mpy-cross on PATH. It writes the editable project, an archive and Relay-PicoCalc.zip. The CTest case uses a temporary folder. New example copies have new IDs, so packages from separate runs can differ.

In the offscreen editor, the first misleading cue was a completed dashboard task with only three of four levels connected. That task now opens Game Flow and shows Attention until connected. The scripted check used both the default layout and a compact ribbon with Project Explorer hidden and Beatmap moved onto the canvas. Shift+F10 opened Beatmap. A tap and a three-step hold generated music. After unlinking, moving the tap to another lane preserved the score through Apply, Undo, Redo and save. These were scripted checks. First-time participant observations and audible sync are still open.

A failed direct retry used to discard the key and replace the entrance save. The desktop game test now checks the key at entry, after a miss and retry, and on arrival at Dungeon. The [shared replay](tests/relay_route.py) also restarts the player, chooses Continue, scores 100% on Left and O, opens the dungeon door, solves Maze and checks Report back in Lumen. Both the [Picoware simulator](tests/relay_sim.py) and the silent temporary PicoCalc slot completed that route.

The Pico 2 W run used the 320 × 320 screen at 240 MHz. The compiled player was 101,068 bytes and its data file was 273,434 bytes. Startup took 3.32 seconds. Free heap was 83,408 bytes after launch, 79,760 on Continue, 69,264 at Dungeon, 78,000 at Maze and 31,056 back in Lumen. These are samples, not a continuous low-water measurement. The test used decoded input with the speaker disabled. The two logs were backed up, temporary files and save removed, and Picoware restarted. The update prompt was left untouched. Physical MIDI testing is deferred. See [MIDI and editor coverage](#midi-and-editor-coverage) for the software checks.

## Rhythm authoring follow-up

The [editor test](tests/studio_tests.cpp) exercises the integrated Beatmap dock, dashboard shortcut, Audio Studio cancellation, hidden playback, changed target and linked Apply at 920 × 680. The [MCP test](tests/check_foundry.py) checks score generation in both directions, unlinking, manual edits, replacement confirmation, Undo, save and reopen, and Problems in every stage. The [simulator replay](tests/foundry_sim.py) checks missing and obsolete saves, Continue into the second machine after restart, a fresh start and all 364 hits against 352 speaker attacks. The 12 simultaneous pairs share one voice.

These checks used disposable copies. They did not install the new menu or test an existing save on the board. The hardware measurements below belong to earlier builds.

## Seven-lane timing check

The player heard tones during the four-lane test and reported a mismatch. The old loop had 606 attacks outside the chart and 15 silent strike positions through the last note of each stage. The original timing probe checked the clock but could not detect that mismatch.

The [updated example](scene/rhythm.cpp) builds editable Audio Studio arrangements from its chart. Left, Down, Up, Right, 9, O and 0 play C4 through B4 respectively. Each of the 13 pairs sounds the higher pitch once. A tap lasts one step and a hold ends at its chart tail. The example uses a separate arrangement at the tempo change. Chart and score remain independently editable after creation.

The editor keeps the Beatmap dock, drag and erase gestures, keyboard access, draft guard and Undo. The lane count is exposed by `tiles.edit` and `tiles.inspect`. Missing lane counts load as four. Apply and Cancel were visible above the grid at 100% and 150%. The exported source archive reopened in an isolated editor and produced both tested files byte for byte.

The [new probe](tests/foundry_budget.py) samples the pitch given to the AudioNote constructor and timestamps the forwarded play_note call. Reading the native left_frequency field directly returned a bound setter on this firmware. The first probe run stopped after one stage and its temporary slot was removed. The corrected probe checks the expected pitch of every cue, reports timing relative to the chart, and rejects early calls or delays above 55 ms, half the tightest hit window. This measures software calls. It does not measure speaker propagation, display scanout or physical key latency.

The next run measured a 58 ms delay at the boss tempo change. Predecoding the faster score and avoiding a new display transfer in the final 35 ms before the switch reduced the largest delay in that stage to 36 ms. A temporary run stalled over USB and required a manual power cycle. The saved log ended after launch without a traceback. After recovery the temporary files were verified, backed up and removed. The cause of the stall remains unknown.

The final PicoCalc replay scored 359 Perfect and five Good judgements with zero misses. The 351 speaker attacks matched 364 chart notes including 13 simultaneous pairs. Mean delay was 11.1 ms. All scheduled pitches and releases passed. The desktop real-time simulation passed the same chart with 364 Perfect judgements.

| Stage | Tone starts | Mean delay ms | Largest delay ms | Largest release delay ms |
| --- | ---: | ---: | ---: | ---: |
| Ignition | 42 | 10.4 | 25 | 25 |
| Stamping Press | 56 | 10.4 | 26 | 25 |
| Glassworks | 69 | 10.0 | 25 | 24 |
| Turbine | 87 | 12.5 | 29 | 24 |
| The Overlord | 97 | 11.4 | 36 | 30 |

The temporary replay passed Back and desktop updates twice, including relaunch. Temporary files were removed. The installer verified both files after promotion, confirmed the original save was unchanged and restarted Picoware. The previous checkpoint belongs to the four-lane schema. The new example starts a fresh shift. The old module, data and checkpoint were backed up together.

## Original four-lane result

The exported Beat Foundry campaign reached **POWER RESTORED!** on the PicoCalc with 364 of 364 scripted hits both with and without native audio. This covers key state handling after decoding, game logic, software timing, SD loading and the Picoware audio calls. Switch latency, audible quality, acoustic sync and long-loop drift still need observations.

## Reproduction and changes

- Studio working tree based on `d5eba73`, including the pending rhythm player. Picoware simulator checkout `309ded38`. Device reported Pico 2 W RP2350, MicroPython 1.30.0-preview `68993f3eeb-dirty` built 26 December, board ID 3, 240 MHz after launch, 320 × 320, display mode 1. The game is 2D.
- Original installed bytecode failed [the simulator hold replay](tests/foundry_sim.py) at the first hold in Stamping Press. Empty keyboard polls discarded the physical key while the rhythm player still owned the hold. Preserve lane keys until release and clear the rhythm state on room exit. The replay now includes idle polls during long notes, a failed first attempt, a retry, 364 Perfect judgements and the tempo change.
- With only that fix, silent device input gaps reached 136.1 ms in Ignition and 131.1 ms in Glassworks. The first three stages ran at 11.8, 14.0 and 12.0 drawn frames/s. Glassworks missed one note with a maximum press delay of 151 ms. That run stopped after stage three.
- A separate warm-up call and timed batches in Ignition isolated rendering. Ten complete draws averaged 94.23 ms each, ten display swaps averaged 20.72 ms, twelve sprite draws averaged 18.05 ms and fifty updates with drawing suppressed averaged 0.80 ms. A hundred fills with fresh position and size vectors averaged 1.315 ms each. Reused vectors took 0.028 ms and the native rectangle call took 0.026 ms. These are overlapping Python-to-driver timings, with no wrapper overhead subtracted.
- Use the native rectangle call where present and keep the portable fallback. Prepare the two stage frames and the shift music before starting the chart. Set the origin after loading Start music and use elapsed chart time for fixed-step playback, including the boss tempo change. This avoids carrying a late poll into every following step.

## Measurements on the PicoCalc

Each run used a separate verified SD slot, offline desktop, Picoware AppLoader and [the same workload](tests/foundry_budget.py). Press and release edges were injected one at a time through the decoded input path, including idle polls and successive edges for paired notes. The run loop sleeps 1 ms after very short calls. Frame rate counts changes of the player's draw marker over elapsed gameplay time. P95 is the lower edge of a one-millisecond bin for calls that drew a frame. Gaps are measured between poll starts. Stage loading, menus and the initial event schedule are outside the frame sample.

| Stage | Silent fps | Silent max gap ms | Audio fps | Audio P95 / max draw call ms | Audio max gap ms | Audio perfect / hits | Audio low / post-GC bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ignition | 28.0 | 46.5 | 28.0 | 38 / 43.6 | 47.3 | 42 / 42 | 112704 / 130576 |
| Stamping Press | 28.4 | 53.2 | 28.5 | 36 / 44.4 | 48.0 | 56 / 56 | 108256 / 129392 |
| Glassworks | 28.5 | 47.8 | 28.4 | 38 / 45.4 | 49.1 | 69 / 69 | 106816 / 126384 |
| Turbine | 28.1 | 51.6 | 28.0 | 39 / 51.4 | 55.1 | 91 / 93 | 102368 / 123456 |
| The Overlord | 28.6 | 50.0 | 28.4 | 40 / 49.5 | 53.2 | 101 / 104 | 99104 / 121696 |

The audio run initialized Picoware audio before loading the game. It reported volume 100, a 1.27 s initial app load and 1.00–1.20 s stage launches. Maximum scripted press lateness was 66 ms. The lowest silent post-GC reading was 138736 bytes. Heap measurements include the input harness. These short runs cannot establish leak behavior.

The native run sampled an active tone at 950 music transitions. The silent run sampled none. Scheduled step deadlines had 0 ms residual modulo the current step, compared with 47–48 ms before alignment. Each final run counted one interval longer than 1.5 steps in the boss level. The counter spans a track replacement and does not establish a dropped or audible note. Absolute playback delay can still be as large as a poll gap. No microphone recording was made.

Both temporary runs exited through Back, passed 30 desktop updates, relaunched, exited again and passed 30 more updates. The harness verified temporary file removal and restarted Picoware. No firmware or settings changes were required. The earlier USB stall did not recur here. Its cause is still open.

## Original four-lane package and restart

The first real-time simulator run was terminated during the fifth stage. A full rerun completed with 364 Perfect judgements. The original installed module and data matched the previous export. Both were backed up, along with the flow save. The Studio installer verified the replacement on SD and the save checksum stayed unchanged. Picoware restarted to its update notice and released the serial port. No firmware update was accepted. The full device campaigns used temporary slots containing the identical module and data. The installed slot was left for the player.

## Repeat the checks on the seven-lane build

1. Package an editable example copy named BeatFoundry with mpy-cross. Keep the two game files together. The tested module SHA-256 was `a4a118eca0575d5c7788e0c7b0afb9afd338a98668799ab7dde7f8f0696d5eb8` and the data SHA-256 was `16417b8ca6a8336374479c0725a3b700fba4e4304df5fcb255664ea938ca7da5`.
2. Run the beat-foundry CTest for deterministic behavior. For real-time simulation extract the package in an empty directory. From there run the Picoware desktop MicroPython binary with `-X heapsize=4m /absolute/path/to/tests/budget_sim.py /absolute/path/to/Picoware BeatFoundry --speaker`. Output is muted.
3. For an explicitly authorized board run, put BeatFoundry-PicoCalc.zip in the package directory. Run `python3 tests/creator_board.py PACKAGES --budget BeatFoundry --temporary-sd --port PORT --uid UID --log-backup PRIVATE_DIRECTORY` with mpremote available. This interrupts Picoware and restarts it. Append `--speaker` for the separate audible run.
4. For Linux with ALSA sequencer access, a C compiler and libasound headers, run `python3 tests/check_alsa.py build/pico-scene-studio --isolated-alsa`. The test selects only the source and sink it creates. No physical MIDI device is required.

## MIDI and editor coverage

The [ALSA loopback](tests/check_alsa.py) passed a chord, sustain, controller and pad input, five blocked echoes, Song Position Pointer at tick 960, clock to 1080, Stop, Continue to 1100, disconnect while holding a key and a ten-event take. Reconnecting, explicit SysEx in both directions and outgoing position, Continue, clock and Stop also passed. Five send-to-status samples were 9.32–10.29 ms including MCP polling. Physical instruments, cables, Windows and macOS backends were outside this test.

Twenty creator tests passed during review. Ten relevant suites passed again after rebuilding the player, covering Studio, world, parity, player, King rebuild, example games, rhythm editor, Beat Foundry, Audio Studio and offline help.
