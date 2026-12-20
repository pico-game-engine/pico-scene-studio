# Compose music and sound effects in Pico Scene Studio

**Implementation status** · [Back to the Studio roadmap](ROADMAP.md)

Start with Gem Trail. Write a melody, draw a rising sound for collecting a gem and hear both while playing. Everything from the first note to the packaged game should work inside Studio, without a separate audio program or knowledge of frequencies.

**First target: PicoCalc with Pico 2 W running Picoware MicroPython from SD.** Keep composition, synthesis and conversion on the desktop. Give the device compact playback data and keep input, rendering and SD access responsive. Use **Target board** and **Preview board** to select tested playback behavior. Mark untested audio capabilities as unknown even when the display is supported.

## Current build

The [A1 composer](help/43-audio-studio.html) is available under **Gameplay → Audio Studio**. [Gem Audio](examples/Gem%20Audio.picoscene) contains the Firefly loop and Crystal pickup sound. Desktop and simulator checks cover composition and playback rules. Export WAV renders a listening copy on the desktop. Game packages still use the existing tone player.

**A0 remains open on hardware.** No physical timing, speaker output or memory measurements have been made for this feature. A2–A5 are planned.

## Existing playback format

The [published Track manager](https://github.com/pico-game-engine/pico-scene-studio/blob/cd2751626758e53c0900f4a36f70e4a7ad9fffcf/help/36-live-props.html#audio) already previews tones and saves presets on the creator’s computer. **Play sound** and **Loop music** each store a copy of a sequence. **Stop music** ends a loop. A sequence has up to 32 steps, one shared step length of 40–2,000 ms and pitches of 40–5,000 Hz. Zero means silence.

Desktop Play has separate music and effect outputs. The [Studio SD player](https://github.com/pico-game-engine/pico-scene-studio/blob/cd2751626758e53c0900f4a36f70e4a7ad9fffcf/scene/gameplay.py#L691-L719) schedules one tone at a time, gives effects priority and resumes the melody at the next note. This is the current player policy. The board may support other playback methods.

## A0 · Prove that the game keeps moving

The [Picoware MicroPython binding](https://github.com/jblanked/Picoware/blob/ab992746f224100ae2ae2c92e99283a1a035952c/src/MicroPython/audio/audio_mp.c#L121-L141) calls a blocking tone function. On the [PicoCalc PWM path](https://github.com/jblanked/Picoware/blob/ab992746f224100ae2ae2c92e99283a1a035952c/src/MicroPython/audio/audio.c#L2265-L2309), an audible 125 ms step can hold the calling game loop for 125 ms. The simulator returns immediately. Check the installed firmware revision before drawing conclusions about a device.

1. Run the same short loop and pickup sequence in the simulator, then on PicoCalc. Compare movement with silence, music alone and rapid pickups in Gem Trail and a busy Beacon Run room. Include held input, a short tap during a long note, Back, restart and relaunch.
2. Log the longest gap between input polls, frame times, free heap before and after audio starts, missed notes and loop drift. Check the quiet baseline against the game’s frame budget. Record the board, firmware and build with the results.
3. Try rendering a short loop and effect to PCM WAV in Studio and playing them from SD with the existing [WAV player](https://github.com/jblanked/Picoware/blob/ab992746f224100ae2ae2c92e99283a1a035952c/src/MicroPython/audio/audio.c#L2629-L2685). Measure file-open delays, loop gaps, overlap and contention with scene loads. If compact tones need a nonblocking firmware API, track that dependency separately. Moving the same blocking call into a frame timer still stalls the frame.

**Ready when** a physical run shows input and rendering continue during sustained notes, the short tap registers, the game stays within its frame budget and Back stops all audio. Record the passing playback method and its cost before making it the default. Keep silent play available if audio fails.

## A1 · Compose a loop and a pickup sound

Open **Gameplay → Audio Studio** from the ribbon or **Audio Studio…** on a sound or music node. Offer two views with shared **Play**, **Stop**, **Loop**, a moving playhead and Undo/Redo. Make it possible to start a clip before creating a gameplay rule.

| Music | Sound FX |
| --- | --- |
| Show a piano keyboard down the left and beats across the top. Click to place and hear a note, drag to move it, erase to leave a rest. | Show pitch from low to high against time in milliseconds. Draw a stepped rise or fall, edit individual points and insert silence. |
| Start with a 16-step bar in 4/4. Offer a second bar, tempo in BPM, octave selection, keyboard entry and copy/paste. | Start from **Coin**, **Jump**, **Laser** or **Hit**. Adjust pitch range, step length and step count while auditioning the result. |

Use the existing sequence format for editing and compile it for the playback method verified in A0. Allow one pitch per step. Show the effective tempo after conversion to whole milliseconds and explain any value outside the supported range. Keep exact Hz entry available. Default to the target preview, including rests and effect priority. **Use track** updates the selected node once. **Cancel** leaves it unchanged.

Run **Generate** and **Mutate** in Studio. Let creators lock rhythm or pitch, audition variations and save the chosen steps. Scale highlighting, arpeggios and rhythm presets also work with one note at a time. The game needs only the finished sequence or rendered clip.

**First playthrough**

1. In Gem Trail, write a bar at 120 BPM. Put C4, E4, G4 and E4 on steps 1, 5, 9 and 13. Leave the other steps empty. The playhead should wrap every two seconds.
2. Draw a three-step rising effect at 80 ms per step. Listen to the 240 ms chirp in isolation, then trigger it over the loop using **Test FX** in the Music view.
3. Connect the loop to the start of play and the effect to a pickup. Turn off **Play pickup sound** to avoid a second chime. Use **Stop music** on completion.
4. Save, reopen and press **F5**. Each gem should score once, play one chirp and let the tune continue. Restart should begin on the first beat with only one loop.

**Ready when** this works on desktop and in the exported simulator game. Compare note order and effect priority on a physical PicoCalc before marking the preview as device-verified. Existing tracks such as **Meadow** must reopen and play unchanged.

## A2 · Share audio across a project

- Add **Music** and **Sound FX** to the project browser with preview, rename, duplicate and **Find usages**. Save editable clips with the project. Keep the local preset library for copying sounds between projects.
- Let a node reference a clip by stable ID or keep an independent copy. Offer **Make unique** before editing a shared sound. Leave existing inline sequences intact until the creator chooses to link them.
- Include sources in **Archive Project** and only referenced playback data in **Package Game**. Deduplicate identical clips. Show SD bytes separately from runtime memory. Include any external audio files in USB installation and verify paths on a clean card. Report a missing clip with a link to the affected node. Keep standalone scenes portable by embedding their required audio.

**Ready when** two rooms use one door sound, a rename preserves both links and making one copy unique lets the rooms sound different. Reopen the archive on a machine with an empty preset library and play the packaged game.

## A3 · Arrange complete songs

- Add drag-to-resize notes, rests, ties, grid snapping, transpose and pattern duplication. Let the creator audition a selection or start at the cursor.
- Arrange named patterns along a song timeline. Mark an intro and a loop region. Add **Play music once** for fanfares and keep **Loop music** for background tracks.
- Store durations in musical ticks. Compile patterns to compact, versioned note events with durations. Reuse repeated patterns and carry fractional timing forward to avoid drift. Keep the original fixed-step reader for older scenes and saves.
- Extend validation, desktop Play and the SD player together. Show the target’s event and storage limits before export. Flag a note that would be cut short or a pattern that would be dropped.

**Ready when** an intro plays once, a four-bar section loops and a victory phrase ends cleanly. Check ten repeats against the expected beat positions, including a tempo that produces fractional milliseconds. A held note should sound continuous across a bar line.

## A4 · Design effects and control playback in game

- Add editable pitch curves, stepped arpeggios, repeats and bounded pitch variation. Show the exact steps a target will play over the drawn curve. Add noise, waveforms and volume envelopes only where the output supports them.
- Give effects priority, a retrigger cooldown and a choice to restart or ignore a repeated trigger. Let the creator preview a busy scene by firing several effects over a loop.
- Add **Keep music across rooms**. Define pause, resume, replacement, save/load, restart and exit behavior in both players. Show the active clip and any interrupted or skipped effect in **Play Inspector**.

**Ready when** a repeating footstep cannot drown out a pickup, a door transition keeps the tune running when requested and exiting leaves no sound behind. A game with unavailable audio must still accept input and award the pickup.

## A5 · Expand only within measured limits

Use PicoCalc with Pico 2 W as the first target. Compare silence, music alone and music with rapid effects in Gem Trail and a busy 3D room. Record free heap, frame times, timing drift, missed notes and package size. Keep desktop, simulator and physical results separate. Listen on the device for clicks, gaps and stuck notes.

| Creator request | First implementation to try |
| --- | --- |
| Instruments, chords, drums and envelopes | Mix the arrangement into a single loop on the desktop if SD playback passes A0. Show the resulting file size and let the creator audition the exported file. |
| Adaptive music | Switch between short exploration and combat loops at a pattern boundary. Test the transition while loading a room. |
| Overlapping effects | Test one music stream and one short effect first. Where overlap fails, offer a preview of the interruption policy or a simplified arrangement. |
| Other boards | Check Cardputer and ADV separately. For buzzer targets such as POOM, offer a one-note arrangement with rests. Preserve visual gameplay cues on silent targets. |

Defer live synthesis, spatial mixing and additional streams until measurements justify them on a named board. Keep MIDI import on the desktop. Warn before export and require an explicit choice before dropping parts from an arrangement.

**Ready when** the board profile states what was tested, the compatibility report identifies unsupported audio and both packaged examples run from a clean SD install. Repeat the checks for each additional board before claiming support.

## Help and examples

With each editor change, update the matching offline guide and capture the actual editor using the example scene. Start with a numbered **Compose music and sound effects** article linked from Help Contents, the Node Editor and the existing Track manager walkthrough. Check that searching for “piano roll”, “sound FX”, “music loop” and “pickup sound” reaches the right steps.
