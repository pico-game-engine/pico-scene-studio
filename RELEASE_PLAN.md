# Pico Scene Studio 2.0.0-beta.1 release plan

**Decision** · Hold the merge until the release candidate passes the checks below. Keep new features on hold during this work. The target is a public GitHub prerelease for Linux, Windows and macOS.

## Review baseline

The review covered `dev` at `2e28fad`, 25 commits ahead of `main` at `975bed1`. Recheck both branches before opening the pull request. The clean Linux Release build and AppImage passed startup. All 17 examples produced project archives and compiled player ZIPs with `mpy-cross`. The initial CTest run passed 33 tests, failed king-player without the compiler and skipped gameplay-parity without the simulator. Both passed separately with those dependencies. Windows and macOS packages remain unverified.

## 1. Fix the release blockers on dev

### Adventure playback on Windows

- [x] Replace the long Python command arguments in [the adventure player](scene/king.cpp) and [font preview](scene/bitmap_font.cpp) with a shared launcher. Write the bundled script to a unique temporary file, keep it alive until the process exits, and clean it up on exit and cancellation. Preserve isolated Python mode, debugging, save paths and the existing input and output protocol.
- [ ] Exercise Play Room, Play Game, the debugger, cutscene scrubbing and font preview from a Windows path with spaces and non-ASCII characters. Verify restart, cancellation and missing Python. Check the same launch paths on Linux and macOS.

### Dependency handling

- [x] Configure Python 3 and a firmware-compatible, pinned `mpy-cross` in the [desktop workflow](.github/workflows/scene-studio.yml). Make missing required tests or tools fail the release job. Run [gameplay parity](tests/check_parity.py) with a known Picoware simulator in a dedicated Linux job. Require an actual pass there.
- [x] For this beta, document external tools explicitly. Python 3 powers adventure playback and font preview. Standalone adventure export requires `mpy-cross`. Keep source export available where supported. Reserve `mpremote` for USB installation.
- [x] Test absent and failing tools as well as successful installations. Report the affected command and how to fix it before writing output. Verify existing files survive failures. Keep basic startup usable with optional tools absent.
- [x] Before changing any UI, compare the running editor, [workspace guide](help/15-workspace.html), [ribbon guide](help/42-ribbon.html) and existing build diagnostics. Reuse inline feedback, preserve drafts and route editor and MCP through shared checks. Update affected help and screenshots with the change.

### MIDI package checks

- [x] Change [the startup check](scene/main.cpp) to require successful [RtMidi initialization](scene/midi_ports.cpp). An initialized backend with zero ports must pass. An unavailable or missing backend must fail. Test all three states without physical MIDI hardware.

**Phase 1 passes when** the regression tests above pass locally where supported, Linux runs the complete test suite with its dependencies, and dependency failures produce actionable messages. Native Windows and macOS results are required in phase 2.

### Local results on 28 December 2026

- The Linux Release build passed 36 of 36 CTest tests with no skips, including migration, recovery and simulator parity. The seven affected checks passed again after final edits. The run used Python 3.11.16, `mpy-cross==1.29.0.post2` (v6.3), Picoware `309ded38` and MicroPython `68993f3`. The MCP workflow took 53.46 seconds against a 60-second limit. Its timeout is now 180 seconds to accommodate slower runners.
- The workspace and ribbon guides and the running editor showed that other build commands already use Build Output and Problems. The adventure command now uses those panels and the existing Retry Build action. The editor and MCP share the compiler checks and report. With the compiler missing at 150% scaling, the canvas stayed enabled and the problem could be reopened and retried after restoring the compiler. No additional editor or draft state was needed.
- Linux passed playback and debugger restart from a temporary path with spaces and accented characters, cutscene and font previews, and cleanup. Missing and failing tools were tested separately on Linux. Native Windows and macOS results remain open.

## 2. Verify the release candidate before merging

- [x] Create baseline projects with the current `main` build. Open copies in the candidate, edit, save, reopen, archive, restore and export. Compare scenes, assets, rules and game behavior. Verify original files remain unchanged. Include the existing [migration and recovery tests](tests/check_integrity.py).
- [x] Update [release notes](CHANGELOG.md), [setup instructions](README.md), [offline packaging help](help/13-packaging.html) and [dependency notices](THIRD_PARTY.md). Check the four blank presets, 17 examples, platform requirements, unsigned package instructions and known limits against the candidate. Verify version strings and artifact names.
- [ ] Open a `dev` to `main` pull request. Run the full desktop matrix on the proposed merge. Include example and packaging changes in workflow triggers. Record the tested commit, platform, dependency versions, results, skips and artifact checksums.
- [ ] Test the actual Linux AppImage, extracted Windows ZIP and macOS app outside the build tree. Start with a clean profile. Check launch, help, New Game, example creation, Play, save and reopen, adventure debugging, font preview and export. Confirm native MIDI backend checks on Windows and macOS without connecting the board.
- [x] Rebuild and archive all examples on Linux, inspect each game ZIP, run [the three teaching projects](tests/creator_release.py) from the package and replay all three King endings. Check simulator parity and the mixed Relay route. Record failures and rerun affected checks after fixes.

### Linux candidate evidence

- The `975bed1` build generated 11 projects with 19 levels. Copies passed the full round trip above on the local candidate based on `2e28fad`. The checks compared serialized scenes, rules, asset hashes, initial state and one interaction per project. They excluded random seeds and compared counter names because starting values can vary. All 146 original files retained their hashes.
- All 17 example project archives and player ZIPs passed integrity checks. Each player ZIP included bytecode and game data. The AppImage passed startup and adventure tooling checks. The packaged editor exported all three teaching projects, replayed all King endings and produced matching story and artwork data. Its Relay export completed the silent simulator route with 100% tap and hold accuracy.
- Local `PicoSceneStudio-x86_64.AppImage` SHA-256 was `cc0cbef631f3cde6838d8fcca8e3b9ed54ea24daf2494069b4303f0342adfb23`. Record fresh checksums for artifacts built from the proposed merge.

**Merge only when** all three native builds and installed package checks pass, the required simulator run passes, previous projects survive the round trip, and no known launch, data loss or advertised export blocker remains. Review the final diff and keep the evidence with the pull request.

## 3. Publish the beta after approval

- [ ] Verify the merged tree matches the tested candidate. Rebuild and recheck from the exact release commit if it differs. Keep the current `main` commit ID for rollback.
- [ ] Tag the verified commit `v2.0.0-beta.1`. Prepare a draft GitHub prerelease with versioned AppImage, Windows ZIP, macOS ZIP, SHA-256 checksums, installation instructions and known issues. Keep publishing permissions separate from pull-request checks.
- [ ] Compare the upload checksums with the tested files, publish the prerelease and verify public downloads. If a serious regression appears, withdraw the affected download and issue a new version after retesting.

## Before stable 2.0.0

Follow the [remaining roadmap](ROADMAP.md#remaining-development). Observe a first-time creator and time a first playthrough of King. Verify sustained PicoCalc rendering, memory headroom, physical D-pad response and audible synchronization. Investigate the USB stalls before claiming reliable hardware playback. Check archive portability on another computer.

## Deferred hardware checks

Physical MIDI input, clock changes, disconnect and reconnect remain unverified for this candidate. Resume them when the board is available. The beta can proceed without the board. Automated MIDI tests and native RtMidi startup checks still apply.
