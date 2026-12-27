# Sprite Animator workflow audit

The [offline walkthrough](help/57-sprite-animator.html) covers drawing, importing a sheet, rendering a mesh, publishing an animation to a room and editing a tile. The [shortcut guide](help/08-shortcuts.html) covers the surrounding editor.

## Findings from the editor

| Task | Friction found | Current behavior |
| --- | --- | --- |
| Find the tool | The old painter required a placement first. | File → Sprite Animator, Insert → Sprite Animator, Ctrl+Shift+A and the adventure tools start a new draft. |
| Keep drawing | The initial toolbars used a different layout. Closing search could leave keyboard focus outside the canvas. | The scene ribbon supplies tabs, pins, More and F10 key tips. Ctrl+Shift+P searches sprite actions and returns focus. F1 lists actions for the current kind of sprite. |
| Edit the intended item | A selected model, a filtered list result and a saved project model can have similar names. | Model menus use the clicked key or saved asset ID. The scene canvas keeps its pie menu and the pixel grid keeps right-drag erase. |
| See a change | A transparent first frame could hide a placement in the room editor. | The room canvas uses the first visible frame. Playback keeps the authored order, including empty frames. |
| Preserve work | Replacing a model, moving shared artwork or changing the global ribbon would affect unrelated work. | Rendering uses a copy. Independent placements keep their own art. Shared sprites list their uses and ask before updating every linked copy. Sprite ribbon settings use a separate profile. Standalone edited drafts have a discard prompt. |
| Edit with limited space | A timing label was clipped and the initial editor exceeded the short display at 150% scaling. | Numbered thumbnails have descriptive tooltips. Short screens use smaller controls and start with the ribbon collapsed. |
| Reuse an animation | Plain PNG cells have no playback duration. | Studio sheets include a StudioHolds text field. External tools can remove it. Cells still slice by width and height. |

## Dock integration

The first version blocked the scene with modal editing dialogs. Sprite Animator now uses Studio’s CanvasPanel and ToolShelf alongside the scene. The launcher toggles the workspace, while direct links target a specific draft. Source setup, shared artwork, shortcuts and recovery use tabs. Range, rename and search use inline controls. File and color pickers are embedded. Destructive changes and edits affecting linked copies still require confirmation.

## Follow-up checks

- **Shared artwork.** Two rooms can use the same named animation. A source lives in its owner room. Saving that room publishes edits to linked placements. Detaching preserves the drawing and layers. Tests cover two identically named entries, preview, Cancel, Undo, save, reopen and removal while in use.
- **Editing.** A rectangle limits drawing and transforms. The frame range repeats an edit across the highlighted frames. Each prop or character can have eight layers. Tile slots retain their fixed palette and one layer. The .picosprite format preserves layers and holds. PNG sheets flatten the artwork.
- **Recovery.** An isolated editor was interrupted after a layered stroke. The restarted editor read the saved cells, reconstructed the document and removed the recovery copy after a separate confirmation. Changes in the 300 ms before interruption can be lost.
- **Imports.** GIF and APNG imports and pose ranges use inclusive endpoints. Trimming a model uses the same camera as the complete motion. Renders remain snapshots of the model. Prop loops are limited to 16 frames at up to 128 × 128 px, with 120 ms timing increments. Character poses keep their fixed gameplay roles.
- **Keyboard.** F1 lists and edits local shortcuts. Conflicting bindings are rejected. The checks cover Studio commands in the default workspaces, narrow and wide dialogs and 150% scaling. Operating system shortcuts can still intercept keys.

## PicoCalc check

A temporary adventure built by Studio ran through the Picoware app loader on a PicoCalc Pico 2 W at 240 MHz in draw mode 1. Four 32 × 32 turntables each used eight poses with a painted overlay and a three-tick second pose. All four advanced together and each second pose occupied 12 of 40 sampled ticks. The timed interval covered the game update and drawing, excluding the wait for the next tick.

| Measurement | Result |
| --- | ---: |
| App startup | 1,245 ms |
| Mean update | 89.4 ms |
| 95th percentile | 118.0 ms |
| Slowest update | 131.0 ms |
| Updates over 120 ms | 2 of 40 |
| Minimum observed free heap | 58,032 bytes |
| Free heap after final collection | 73,488 bytes |

This is one room and one board. The occasional overrun can delay a frame. The test read the player's displayed pose state without evaluating LCD appearance or physical key feel. It removed its temporary files and verified the existing King module and data hashes.

## Design references

[Aseprite animation](https://www.aseprite.org/docs/animation/) informed the timeline and neighboring frame display. [Piskel](https://www.piskelapp.com/) informed the live preview. [Godot’s 2D sprite animation guide](https://docs.godotengine.org/en/stable/tutorials/2d/2d_sprite_animation.html) informed the sheet slicing workflow.
