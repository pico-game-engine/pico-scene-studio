# PicoTennis in Pico Scene Studio

Create a fresh copy from **Project → PicoTennis Example…** or use `project.create` with starter `picoTennis`. Press F9 to start the tour. F5 runs the current court by itself. The project includes the logo, menu, instructions, three courts, retry screens, championship screen and Nightfall track.

Enter or Center starts a serve. Move left or right across five positions. Contact is automatic. Choose Up or Center to return down the line and Down to return crosscourt. The first side to three points wins each court.

## What was difficult to author

| Observation during the editor-only build | Improvement and remaining limits |
|---|---|
| An early fixed-camera version passed compatibility checks and transfer verification but ran out of heap at launch. | Build Output now estimates parser input, compressed code blocks, static partitions, inflate windows and temporary allocations. Verify the installed game through Test Installed Game. Fragmentation and available RAM still vary. |
| Four small billboards took around 190 ms per frame on the initial board. | Rectangular sprites now use native image writes for masked spans. Angled cuts still use polygon clipping. The profiler ranks the top three measured objects by draw time. The example uses meshes. A dedicated firmware call for a full masked, scaled sprite would remove the remaining Python span work. |
| The blocking audio call delayed movement for a full 245 ms step. | Pico 2 W playback now starts PWM immediately and schedules release on the track clock. The example keeps its original pauses during rallies. Other boards retain their existing playback behavior. |
| Each court needed 14 ball timelines to cover the lanes. | Lob projectile accepts integer expressions, a height arc, an optional bounce and a contact test at arrival. Try this in a copy. The example preserves the existing timelines and opponent cues. |
| Moving players and rackets together required paired rules. | Attach prop inherits position, height and yaw at the initial offset. Nested attachments and scale inheritance remain outside this control. |
| Three similar graphs each exceeded 200 nodes. | Share Scene Rules publishes one saved room graph with per-room Start counter overrides. Review all destinations first. This operation replaces whole graphs. Independent court-specific cues should be parameterized before publishing. |
| The old logo required client-side pixel conversion. | The new racket and ball artwork was painted through Studio's flow.edit brush operations. A texture key is also accepted. Images are copied into Game Flow. |
| Two lawn greens were indistinguishable on the board. | Project Settings has a PicoCalc RGB332 preview. The build flags mesh palette collisions. Other display formats can still differ. |
| A successful SD checksum did not prove that the app started. | Device Play verifies, launches, sends a bounded button sequence and returns timings, free heap and a screenshot. Tests exercise the installed program with software button states. Physical keyboard feel and listening quality require human assessment. |
| The original iteration left 221 unused revisions. | Review Unused Assets lists unreferenced records, eligible dependencies and recovery bytes. Bulk recovery needs a current preview. |

## Physical check on 24 December 2026

The PicoCalc Pico 2 W booted Picoware dev 67eb78f0 with the existing 2,048,000-byte internal filesystem. The installed app loaded through ViewManager, displayed the new logo, opened the instructions and returned to the menu. A scripted loss went to Retry. The next tour won all three courts and reached the championship screen, then returned to PicoTennis.

A separate run held Right at the serve prompt for 1,100 ms with music enabled. The player reached the far-right lane. The longest game call during the hold took 106 ms. This measures the game loop, excluding the physical key scan and LCD response.
