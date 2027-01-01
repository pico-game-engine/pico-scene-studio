# Flight paths and attack timing

1 January 2027 · Pico Scene Studio dev, local changes on 4601207

## Workflow review

The previous Properties field showed seven comma-separated numbers. A designer had to compare multiple timer rules and play through the fight to see the result. I checked the running composite editor, graph canvas and Properties alongside the [workspace](../../../help/15-workspace.html#tools), [ribbon](../../../help/42-ribbon.html) and [node navigation](../../../help/23-node-editor.html#shortcuts) guides.

[Edit flight](../../../help/37-game-mechanics.html#flight) uses the existing Tools dock and the tile renderer’s pixel-art drawing routine. The composite button, Actors menu, node shortcut and Properties open the same kind of draft. Moving a handle changes the draft only. Hiding Tools preserves it. A changed map or graph blocks Apply. An existing graph draft keeps its own Apply step.

| Task | Engineering rating | Remaining friction |
|---|---:|---|
| Change the climb | 4/5 | Drag a handle or set Y. The offsets are still relative to home, with negative Y pointing up. |
| Check both attacks | 4/5 | Damage buttons show the dangerous region at the exact scheduled time. Play is needed for player response and tick rounding. |
| Preview a wing | 4/5 | Green shows the target while open. Use the selector to model an earlier stomp. |

No external scripts are needed to author this edit. The [automated workflow](../../../tests/check_flight.py) covers direct access from a wing, both path handles, keyboard Apply and Escape, a hidden draft, stale input, invalid fields, both saved and rules-only graphs, archive restoration, first Play frame and [MCP parity](../../../help/51-mcp.html#flight). There were no misplaced edits in the completed checks and no route mismatch to time. No first-time player study was conducted.

## What the preview models

The slider starts at the selected flight and follows unconditional Start timer edges up to the first repeated trigger or 128 events. Position comes from the same easing calculation as Play. Hit areas move by the whole-cell displacement. The diagram recognizes the paired Enter and Leave floor counter and the `Dive = Target × Open` calculation used by Honeybound. It does not execute user code, simulate controller inputs or predict arbitrary conditional branches. Unscheduled flights get an isolated preview.

## Edited-copy replay

I changed Buzz from −3 to −2 cells in a temporary Royal Apiary copy. I kept its 520 ms travel time and the example’s original timer rules. The bundled project still demonstrates the three-cell climb. Relative to Buzz, Plunge starts at 580 ms, Sting lands at 940 ms, Clear starts at 1,190 ms, Return at 1,670 ms and Gust lands at 6,020 ms.

The [six-level route](../../../examples/Honeybound.trail.json) covers 153 input steps and 63.62 seconds of game time. All 35 checkpoints on both the simulator and PicoCalc matched the desktop reference. The following readings compare each warning with its own strike, so intervening guard damage is excluded.

| Strike | Bear at impact | Health at warning | Health at impact |
|---|---|---:|---:|
| Sting | Ground | 100 | 82 |
| Gust | Ground | 82 | 82 |
| Sting | Air | 82 | 82 |
| Gust | Air | 70 | 52 |

The [independent simulator test](../../../tests/honeybound_sim.py) checked the two-cell height and all four responses before defeating the queen in four hits. The hardware run used a separate Games entry on PicoCalc Pico 2 W, RP2350, MicroPython 1.30.0-preview build 68993f3eeb-dirty. The temporary module and data were removed and the installed Honeybound module, data and save hashes verified. Firmware was unchanged. This was a functional replay, without frame profiling.
