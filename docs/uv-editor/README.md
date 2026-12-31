# UV editor audit and roadmap

31 December 2026 · Pico Scene Studio · [dev at 11b9689](https://github.com/pico-game-engine/pico-scene-studio/tree/11b96895f49fcec06e4696633ec9bd2c2de61212)

## Implementation review

The audit below describes the starting point at the linked revision. The working tree now has a dedicated **UV** tab in the Asset Editor. See the [offline walkthrough](../../help/25-textures.html#unwrap), the [MCP examples](../../help/51-mcp.html#uv) and the [regression fixtures](../../tests/mesh_tools.cpp).

![The Studio cylinder with the wall selected, two cap islands and editable seams](../../help/images/asset-uv.png)

The tab shares the Model ribbon, search, pins and overflow, the Texture split canvas and the existing 3D camera controls. It adds a draggable divider and single-pane views. The UV preview borrows the shape tool’s Apply and Cancel pattern. A separate bounded history lets a user undo several cuts and transforms before accepting one asset edit. The preview owns no window or event loop. Controls and shortcuts route to [the UV controller](../../scene/uv_editor.cpp). The controller and MCP use [the same operations](../../scene/uv_tools.cpp).

The implementation uses shared-edge topology, exact triangle unfolding for developable surfaces and a sparse least-squares conformal solve for curved surfaces. A weighted spanning forest proposes cuts while keeping paired triangles together. The packer normalizes density and tests quarter turns against occupied pixel rows. It preserves locked regions and packs matching coincident stacks together. All computation runs locally. No external UV service or paid component is required.

The acceptance fixtures cover the one-piece cube net, six-face box, cylinder, curved patch, UV-only files, cancellation, target changes, anchors, stacks, paint transfer and the MCP preview/save/inspect path. A separate release-build timing run on a planar 32 × 32 quad grid (2,048 triangles, 128 × 128 texture) averaged about 11 ms for Auto Unwrap, 8 ms for Pack and 1.6 ms for Check. These are local samples on a simple mesh.

A separate round-trip check exercised ten primitives at all three image sizes with both seam strategies. Sharp edges passed all 30 cases. Fewer cuts passed 27 and safely rejected the torus at each resolution. All 57 successful layouts preserved mesh, UV, texture, seam and pin data through project export and reimport. A solid green texture baked to the expected RGB565 face color. The Qt mesh tests also passed with AddressSanitizer and UndefinedBehaviorSanitizer instrumenting the new controller and UV engine, including a leak check on exit.

**Limits and follow-up.** Seam suggestions use local geometry. They do not optimize visibility from game cameras. Fewer cuts can fail on a torus, in which case Studio rejects the overlapping result and offers Sharp edges. Copy and Stack require matching face and corner order. Density and stretch are visual estimates. The packer makes a conservative fit, with no promise of global optimality. Painted transfers use nearest-neighbor sampling. Topology replacement can clear marks. The live Blender, physical PicoCalc and long-session release checks below remain separate from offscreen Qt and package tests.

## Repair before unwrapping

The existing **Cleanup** command handles duplicate and zero-area triangles within a selection. On the bundled house, the ceiling and roof base use different diagonals. Their triangles have different vertices, so ordinary duplicate detection misses the shared internal surface. **Repair Mesh** also checks for opposing quad caps with matching rims, crowded edges, disconnected vertex neighborhoods and inconsistent winding.

In Model, the command uses the existing fixed mesh preview, diagnostics, Enter and Esc. In UV, it works on the current draft with local Undo, so the user can repair and unwrap before applying a single edit. Both ribbons, the Tools buttons, Ctrl+Shift+R and [MCP](../../help/51-mcp.html#repair-mesh) use [the same repair logic](../../scene/mesh_repair.inc). The [walkthrough](../../help/24-asset-editor.html#repair) explains the small corner offsets needed by the position-based mesh format, the risk to intentional backfaces and when to use Fill Hole.

A read-only check on copies of six bundled meshes and 32 local imports verified repair, asset serialization, reloading and Sharp edges Auto Unwrap. The imported files are local test data. To check both sizes independently, a second pass used unpainted copies. All 38 passed the overlap, winding, collapse, bounds and invalid-geometry checks after reloading at both sizes. Subpixel faces remained on 31 models at 64 × 64 and 16 at 128 × 128. Repair does not guarantee enough pixels for every detail or close intentional borders. The repository fixtures cover the house and synthetic junctions without requiring the local imports.

## Original audit

**First release goal — mark seams on a model, press Unwrap, inspect the flattened pieces and paint each side independently.** Keep both views open in the Asset Editor. Make the first result useful without opening Inspector or entering coordinates.

Studio already stores a separate texture coordinate for every triangle corner. That is enough to display and save a seam-based unwrap today. The missing pieces are tools to choose cuts, flatten the surface, arrange the pieces and correct them directly.

[Current problems](#current-problems) · [Proposed workflow](#proposed-workflow) · [Professional tools](#professional-tools-worth-learning-from) · [Delivery plan](#delivery-plan) · [Engineering notes](#engineering-notes) · [Release tests](#release-tests)

## Try the target result today

[Download three editable examples](seam-examples.zip) · [Connected cube](Cube-Net.png) · [Six separate faces](Cube-Six.png) · [Cylinder](Cylinder.png)

1. Extract the ZIP. Keep the companion files in each example folder together.
2. In **Asset Library → Import assets…**, select one `.sprite3d` file. Open **Edit Asset… → Texture**.
3. On **Cube-Net**, paint a small mark inside the green square with four dots. Orbit the model. The mark should appear on just that side. Undo the stroke.
4. Compare **Cube-Six** and **Cylinder**. The first gives each side room to move separately. The cylinder keeps the wall continuous around the model until it reaches the cut.

![Actual Studio preview of a seven-cut cube with six separately paintable squares connected in a cross](Cube-Net.png)

**What the experiment proves.** A temporary C++ test unfolded Studio primitives across uncut edges, placed the resulting pieces at known positions and exported them through Studio. These are actual editor captures of the resulting UVs. The current editor has no Mark Seam or Unwrap command. The sample files store the finished coordinates. They contain no editable seam flags.

| Example | Cuts on the physical mesh | Result verified after export | Texture | Area covered |
|---|---|---|---|---|
| Cube-Net | Seven edges. Leave five joins between sides | One connected cross, 12 triangles | 128 × 128 | 33.0% |
| Cube-Six | All 12 outer edges. Keep each side’s diagonal | Six islands, two triangles each | 128 × 128 | 50.1% |
| Cylinder | Two eight-edge rim loops and one vertical edge | Three islands, 16 + 6 + 6 triangles | 128 × 64 | 42.8% |

An **island** is a connected piece of the flattened surface. A **seam** is an edge where you allow the two sides to separate on the image while keeping the model joined. Coverage is the sum of triangle areas inside the image for these non-overlapping layouts. It excludes empty space and padding. The two cubes show the trade-off between continuous painting and more pixels per side. These hand-placed examples do not measure optimal packing.

![Studio showing the cylinder wall as a single stripe with two separate caps](Cylinder.png)

All three passed **Check UVs**. Export and reimport preserved mesh, UV and RGB565 bytes. An independent check counted discontinuities along shared edges, reconstructed connected components and verified the companion file hashes. The experiment covers surfaces that can unfold rigidly. Curved meshes, arbitrary cuts and automatic packing still require development and tests.

## Current problems

The **Texture** tab opens with **Pencil** active. The main toolbar offers paint and image commands. The left pane looks like an editable UV map, but clicking it paints pixels once an image exists. Before an image exists the empty view directs the user toward creating one. The first question the editor should answer is **“Do you want to map this surface or paint it?”**

![Current 920 by 680 layout after moving UVs with no faces selected. The footer reports 12 triangles outside the image and zero faces selected](current-narrow.png)

| Priority | Observed behavior | Why it matters and what to change |
|---|---|---|
| P0 | Deselect all, enter **Move U = 0.125**, press **Apply UV transform**. All 12 triangles moved. The footer showed **0 faces selected**. | Empty selection currently means the entire mesh. Make **Whole mesh** an explicit scope. Disable selection-only transforms when empty. Display the affected count on every preview. |
| P0 | Left-click the checkerboard and no UV is selected. With an image the same click paints. Right-drag paints white. | Separate **UV** and **Paint** tools. Keep erase in Paint. Entering UV, choosing a tool or opening a menu must leave the image untouched. |
| P0 | On an unmapped box, applying zero movement, zero rotation and scale 1 created a Box map and an Undo step. After undoing a stroke, **Clear face tint** on white faces erased Redo. | The first behavior is explicitly tested today. Change that contract deliberately. Initialize only through a named mapping action. Compare the resulting state before recording any edit. |
| P0 | A selected-face projection on an unmapped model initializes the whole map in the GUI. A live MCP test on a reloaded untextured box with `faces=[0]` and `projectUV=-1` left 11 triangles with all three UVs at zero. | Share initialization and validation. Offer an explicit whole-mesh base map before the first partial projection. Never silently collapse the other faces. |
| P1 | The Texture selection starts separately from Model and survives a round trip between tabs. Clicking one side selects one triangle. Ctrl+A left the selection at one triangle. | Provide **Use Model Selection**, linked selection between UV and 3D, and direct select-all, box, lasso, linked, invert and clear. Preserve the prior Model selection. |
| P1 | A 90° turn on a 128 × 64 texture changed the length of one edge from 128 pixels to 64 and another from 64 to 128. | Rotation currently operates in normalized coordinates. Default to pixel-space transforms, with an explicit pivot, axis constraints and pixel snapping. |
| P1 | **Check UVs** reported overlap without pointing to the faces. At 920 × 680 the button was below the visible Inspector area. The image pane was 206 pixels wide. | Keep an always-visible issue count. Clicking an issue should select and frame both sides of the problem. Let users resize or maximize either pane. |
| P1 | **Box** and **Planar X/Y/Z** are the only projection choices. Box can stack multiple sides. Model **Islands** follows mesh adjacency. | Preserve projection for intentional texture reuse. Add seam-aware UV islands, unfolding, stitching and packing. Distinguish shared pixels from accidental overlap. |

### What to reuse

- [Asset canvas](../../scene/asset_canvas.cpp) already draws the UV overlay and live model, separates image and 3D navigation, supports UV-only checkerboards and adapts to floating panels. Reuse its view transforms for drawing **and** picking.
- [Asset workspace](../../scene/asset_workspace.cpp) already has separate selections, a mesh operation preview, Inspector, Tools, Undo/Redo and draft validation. Reuse the preview lifecycle and consistent Cancel/Apply row. Keep [painting, image import and tint controls](../../help/25-textures.html).
- [Mesh tools](../../scene/asset_geometry.cpp) provide triangle corners, edge picking, quad mates, adjacency and projection. The current overlap check stops after the first positive pair. It returns a message. Interactive diagnosis needs structured face and edge IDs.
- [Asset document](../../scene/asset_document.hpp) and [serialization](../../scene/asset_document.cpp) already support per-corner UVs without a texture. [Blender exchange](../../help/31-blender.html#uv) remains useful for existing maps. [Generators](../../scene/asset_generator.cpp) currently project UVs and manual edits can clear the live recipe.
- [MCP asset tools](../../scene/editor_mcp_assets.hpp) expose stored corner coordinates via **asset.inspect** and projection via **asset.edit**. The edit preview returned only vertices and mate per triangle. Clients need the proposed UVs, seams and diagnostics before committing.

## Proposed workflow

**Add a visible UV tab beside Model and Texture.** Reuse the same asset, canvas and camera. Keep Texture for painting. Add **Edit UVs** beside the painting tools and **Paint Texture** beside the UV tools. Preserve the existing Image menu shortcuts as routes into the same actions. If the asset has no map, show **Mark Seams**, **Suggest Seams** and **Unwrap** in the empty UV pane. No image is required.

| Always visible | Contextual tools |
|---|---|
| **Select · Seams · Unwrap · Pack · Check** | **Vertex · Edge · Face · Island**, **Mark Seam · Clear Seam**, **Pin · Unpin** |
| UV on the left, live 3D on the right | Draggable split, maximize either pane, checker scale, stretch view, pixel grid |
| **Whole mesh** or **Selection** with count, active tool, issue count | Inspector for precise values, packing, distortion and advanced settings |
| **Cancel** then **Apply** at the bottom right during preview | Enter applies, Esc cancels the active preview. Both return to the same selection and view. |

### First use on a cylinder

1. Open **UV → Seams**. Double-click each rim to mark its loop. Click one vertical edge. Show the cuts in both views and distinguish them from hover, selection and existing open borders. Drag along a path to mark many edges in one stroke.
2. Press **Unwrap** or **U**. Preview the wall as one strip and the caps as two disks. Offer a default packed layout with a one-pixel gap. If a cut is missing, highlight where to complete it. Keep the preview live while the user corrects the seam.
3. Hover over the strip. Its matching faces light up on the cylinder. Click an island and drag it. Turn on the checker to see stretch. **Pack** rearranges unlocked islands without unfolding them again.
4. Press **Apply** once. Switch to **Paint Texture** and draw across two adjacent wall panels. The stripe continues across their shared edge. Undoing the unwrap restores the previous map and seams together after later strokes have been undone.

### Fewer clicks without hidden behavior

- In Seams, left-drag marks, Shift-drag clears and Ctrl-click previews a path from the previous endpoint. A second click commits the displayed path to the draft. Offer visible **Mark** and **Clear** tools and whole-loop selection. During a stroke, apply one operation per edge even if the pointer crosses it twice. Keep the modifier behavior local to Seams.
- In Select, Shift toggles selection. **1/2/3/4** switch UV vertex, edge, face and island modes. **A** or **Ctrl+A** selects all, **Alt+A** clears, **L** selects linked, **G/R/S** move, rotate and scale, **F** frames the selection in the focused pane. Keyboard actions stay out of text and numeric inputs.
- Keep middle-drag orbit in 3D, middle-drag pan in 2D, Shift+middle pan in 3D and wheel-up zoom in. Preserve right-drag orbit and Paint erase. Offer the UV context menu on right-click without a drag in UV mode and via Menu or Shift+F10. Always target the item under the pointer. Offer a chooser for stacked islands.
- Expose **Edit UVs** on compatible mesh entries in the Asset Library, scene object list, property controls and selected mesh commands. Open the exact asset or instance. Preserve the return location. Reuse ribbon shortcuts, F10, command search and pins. Explain unavailable commands on billboards or empty meshes.
- On narrow windows keep **Seams**, **Unwrap**, **Check**, **Cancel** and **Apply** visible. Put secondary tools in labeled overflow. Tool switches, hidden panels and editor reopening must preserve drafts, zoom and focus. Recheck the target after a model edit, a library replacement or a Blender return. Pause hidden playback. Avoid a chain of dialogs.

## Professional tools worth learning from

The following are workflow references. The proposed algorithms are independent Studio designs. Vendor documentation describes the controls and outcomes. It does not establish how a proprietary solver works internally.

| Reference | Useful behavior | Native approach for Studio | Priority |
|---|---|---|---|
| [RizomUV edge selection and auto seams](https://www.rizomuv.com/changelog/) | Preview a path between picks, favor straight paths, select sharp features. | Draw a path before committing it. Weight edge length, turning angle, sharp creases and user-protected edges. Pick a cylinder rim in one gesture. | First release |
| [Maya Auto Seams](https://help.autodesk.com/view/MAYAUL/2026/ENU/?guid=GUID-461CA58E-E485-4F0F-AE45-1DE077C664AB) and [Unfold options](https://help.autodesk.com/cloudhelp/2026/ENU/Maya-Modeling/files/GUID-039FFDA5-3AC5-4CCF-A53E-546CCA6439FC.htm) | Suggest cuts, pin UVs and guard against flipped triangles and intersecting borders. | Show proposed seams as dashed lines. Preserve hand-marked cuts. Offer **Fewer cuts** and **Less stretch** previews with counts and a checker. Reject invalid solutions without overwriting good UVs. | Basic suggestions first, alternatives later |
| [Headus UVLayout](https://www.uvlayout.com/about/) | Local flattening brushes, symmetry editing and automatic stacking. | Start with **Relax Selected** and a distortion overlay. Add a brush that relaxes a local region while pins and its boundary stay fixed. Preview symmetry transfers before copying. | Second release |
| [UVPackmaster](https://uvpackmaster.com/for-blender/features/) and [pixel margins](https://www.uvpackmaster.com/doc4/blender/latest/20-packing-functionalities/30-pixel-margin/) | Pack around groups, keep stacks together, set exact pixel gaps and prioritize detail. | Use a pixel occupancy mask. Preserve locked pieces. Rotate by quarter-turns, reserve a border and offer normal or high detail per island. Display remaining usable pixels. | Basic packing first, locks and groups next |
| [RizomUV similar islands and welding](https://www.rizomuv.com/feature/rizomuv-2020-winter-release/) | Reuse work across matching parts and join neighboring boundaries. | Match repeated panels by connectivity and edge-length ratios. Preview **Copy UVs** or **Stack** for wheels, windows and limbs. Stitch only corresponding model edges. Warn that stacked areas share paint. | Later |
| [Blender seams](https://docs.blender.org/manual/en/5.0/modeling/meshes/uv/unwrapping/seams.html), [selection](https://docs.blender.org/manual/en/4.5/editors/uv/selecting.html) and [editing](https://docs.blender.org/manual/en/4.2/modeling/meshes/uv/editing.html) | Familiar marking, selection synchronization and island operations. | Keep edge marking, linked selection, pins, transform shortcuts and UV/mesh highlighting consistent across the workspace. | Baseline |

**Start with quick path selection, a live checker preview and packing that respects actual pixels.** At 64 × 64 a two-pixel gap costs twice the fraction of a side it costs at 128 × 128. Show the cost before committing. Defer multiple texture tiles, multiple UV channels, large material sets and remote batch processing until a game export can use them.

## Delivery plan

Each milestone includes the same editor and MCP operations, Undo tests, updated offline help and a screenshot from a real sample. The first usable version includes milestones 1–3. A seam overlay alone does not meet the release goal.

| Order | Work | Ready when |
|---|---|---|
| **1 · Safe editing and seams** | Fix implicit scope, identity edits, Redo loss and first-map parity. Add the UV tab, shared command layer, mesh adjacency, visible cuts, mark/clear, loops, paths, seam inference and versioned persistence. | Mark seven cube edges without selecting diagonals. Save seams alone without forcing a remap. Hide and reopen the editor. Save and reload the cuts. Cancel or undo returns to the exact prior state. |
| **2 · Unwrap and inspect** | Cut virtual connectivity. Flatten each piece, pack it into the current image size, draw synced hover and selection, show checker and issue list. Add basic seam suggestions and a safe failure path. | Reproduce all three examples from untextured primitives inside Studio. A missing longitudinal cylinder cut highlights the problem. A curved test patch produces usable UVs. |
| **3 · Direct editing and painting** | Add island/face/edge/vertex selection, box and lasso, move/rotate/scale gizmos, axis constraints, pivot options, mirror, align, snap to pixels, pack again and frame issues. Warn before remapping a painted asset. | Complete a crate without Inspector. The sides paint independently. UV operations leave geometry and texture bytes unchanged. The saved project reopens correctly. |
| **4 · Control distortion** | Add pin/unpin, live re-unwrap, relax selected, angle and area heatmaps, split/stitch, straighten strips, equalize pixels per unit, and alternate seam suggestions. | A curved part can be repaired while pinned artwork stays put. Stitching joins the intended boundary. Undo restores the previous seam set and UVs. |
| **5 · Reuse scarce texture space** | Add locked islands, intentional stacks, match and transfer, symmetry, group packing, density priorities, outline export, image padding and optional paint transfer. | Pack around an existing label. Two wheels can intentionally share paint. Unstacking makes them independent again. Preview warns about pixel loss during transfer. |
| **6 · Production checks** | Revalidate topology edits and generator changes, legacy assets, animated parts, Blender exchange, project archives, Desktop Play, C++ export and PicoCalc color baking. Profile maximum meshes and long sessions. | Every release test below has evidence. Separate physical-device results from desktop and generated package checks. |

## Engineering notes

### 1. Treat seams as cuts in connectivity

- Build one map from each original triangle edge to its incident faces. Group the two directed uses of a manifold edge. Keep triangle and local corner indices as the mapping back to the original mesh. Preserve quad mates, face order, normals, part ownership and animation.
- Existing adjacency compares endpoint positions. Coincident shells, duplicate faces and edges with more than two incident triangles need explicit handling. Do not silently join disconnected geometry. Treat open borders as boundaries. Protect quad diagonals from automatic suggestions.
- Split the **UV** representation at seams. Join corner instances only across uncut, compatible edges. Walk face connectivity to find islands. A seam can split a vertex fan without making a second island. The single connected cube net tests this distinction.
- For existing maps, infer candidate cuts when either endpoint differs across an edge, matching endpoints by 3D identity. Show inferred and explicit seams separately. Preserve coordinates until Apply. Provide **Seams from UVs** for imported meshes. Coincident UVs alone cannot prove connectivity.
- Store explicit cuts and pins in versioned editable metadata. [The current reader](../../scene/asset_document.cpp) accepts versions 1–3 and checks geometry and metadata integrity. Add backward-reading tests before changing the writer. Use compact edge/corner records and validate limits. Preserve the existing runtime six floats per triangle. On topology changes remap only proven correspondences and highlight everything requiring review.

### 2. Choose the simplest flattening method that fits the surface

| Surface | Proposed method | Failure handling |
|---|---|---|
| Planar panels or an already cut box, tube or folded strip | Project planar regions in a local basis. For rigidly unfoldable pieces, place a triangle then rotate each neighboring triangle flat across its uncut edge using its 3D lengths. This is the method tested in the examples. | Check closure around cycles, edge-length error and overlap. Fall back to the general solver if placement is inconsistent. |
| General curved island with an open boundary | Start with [least-squares conformal mapping](https://libigl.github.io/libigl/tutorial/). Use user pins where possible. Otherwise choose two well-separated boundary vertices to remove translation, rotation and scale ambiguity. | Reject degenerate input, singular solves, collapsed UVs, local flips and self-overlap. Highlight the failing region and offer a cut suggestion. |
| A valid result with visible stretch | Compare a short, constrained relaxation pass with the original. Consider [locally injective optimization](https://igl.ethz.ch/projects/slim/) for a later quality mode. Keep pins fixed. | Start from a valid map. Stop if the score worsens or a new defect appears. Local validity still needs a separate global overlap test. |
| Closed surface or difficult topology | Show missing cuts. Preview paths along sharp or less visible edges. For a capped tube, suggest two rim loops and a longitudinal cut. | Preserve explicit cuts and protected edges. Never silently replace the user’s seams or split every triangle just to produce a result. |

**Suggest Seams** should generate a few deterministic candidates. Start with hard edges, natural openings and disconnected parts. Complete closed regions with short paths. Rank valid results by stretch, cut length, number of pieces and usable pixels after packing. Prefer a simple answer. Keep alternative layouts one click away. The scores should report actual values rather than a single unexplained quality percentage.

### 3. Pack for the image that will ship

1. Measure areas and edge lengths in pixel units. Transform `(u × width, v × height)`, then convert back using the same top-left origin. Include 128 × 64 in every test. Offer **Selection center**, **Per island** and **Cursor** pivots.
2. Normalize density by comparing mapped pixel area with model surface area. Reserve locked islands first. Sort remaining shapes deterministically. Try quarter-turns and several size orders. Preserve the relative placement of explicitly stacked pieces.
3. For small atlases use conservative raster masks, pixel gaps and a separate outer border. Validate exact triangle intersections after placement. Opposite sides of a single uncut edge must meet. Unrelated islands must respect the requested gap. Flag subpixel triangles that cover no sample centers.
4. Report coverage, the smallest effective island, stretch and any faces left out. A failed pack keeps the previous layout. Offer fewer cuts, a smaller gap or a larger supported image. Never reduce a requested margin silently.
5. Keep existing UVs outside the edit scope fixed. Treat their occupied space as reserved. If a partial unwrap would tear a shared boundary, offer **Include linked faces** or **Cut selection boundary**. With an existing texture, preview **Keep image fixed** first. Later add **Transfer paint** using matching triangle corners and barycentric sampling, with separate Undo for the image.

### 4. Keep preview, history and automation consistent

- Reuse the Asset Editor’s existing draft lifetime. Snapshot the target asset, instance, topology and revision. A drag updates a temporary result. Apply validates the target and records one change. Cancel, invalid input and an unchanged result preserve Undo, Redo, generator settings, selection and source image. Show that a real manual edit can detach a generator recipe before applying it.
- Extend [asset.edit and asset.inspect](../../scene/editor_mcp_assets.hpp). Proposed `uv` operations include `markSeam`, `clearSeam`, `suggestSeams`, `unwrap`, `transform`, `pin`, `relax`, `stitch`, `pack` and `check`. Accept an explicit scope, triangle/local edge IDs, target size, pixel margin and revision. Keep legacy `projectUV` working through the shared command.
- Return proposed corner UVs, seam IDs, island membership, changed faces, overlap pairs, flipped/collapsed/outside faces, stretch and coverage. Preview performs no writes. Revalidate the target on commit. Preserve existing explicit copy, replace, save and Undo boundaries. A client must be able to inspect the result without driving a dialog.
- Cache adjacency per topology revision. Invalidate only the affected islands on a seam change. Keep one current preview, cancel stale solves and discard late results. Rebuild texture pixels only after image changes. Avoid retaining solver workspaces or raster caches in the 50-step edit history.
- A local synthetic run of 20 **Check UVs** passes over 2,048 disjoint triangles averaged 6.7–6.9 ms per pass. The current pair loop can test 2,096,128 pairs. Use spatial bins and dirty regions before reporting every overlap interactively. Proposed targets on the reference desktop are under 16 ms for hover, under 100 ms for a typical preview and a cancellable background job for longer work. Measure the 95th percentile and retained memory after repeated open, preview, cancel and close cycles.

## Release tests

| Test | Required outcome |
|---|---|
| Box and cylinder | Match the seam and island counts above, without depending on identical UV orientation or packing. Six distinct side marks remain independent. A continuous stripe crosses an uncut join. |
| Sphere, torus, open patch, disconnected and mirrored parts | Valid unwrap or clearly highlighted missing cuts. Preserve intentional mirroring. No accidental welds, overlaps or discarded faces. |
| Zero-area, duplicate, non-manifold and ambiguous edges | Identify exact faces or edges. Keep the prior map intact. Selecting a diagnostic frames the defect in both panes. |
| 64 × 64, 128 × 64 and 128 × 128 | Verify pixel-space rotation, snapping, border and island gaps, locked pieces, stack exceptions and failure when space runs out. |
| Existing artwork and generators | Imported UVs stay unchanged on open. Cancel preserves the recipe and Redo. Applying a remap previews its effect on existing pixels. Undo restores the earlier asset. |
| Editing and navigation | Test a previously unselected item, keyboard-only access, narrow and wide layouts, 100% and 150% scaling, F10, dock/undock, tab switch, reopen, cancel, changed target and Apply. |
| Editor and MCP | Repeat the same operation on a fresh and a mapped asset. Compare UVs, diagnostics, affected scope and revision. Reject stale or invalid indices. |
| Save and export | Verify old and new metadata, UV-only and textured projects, Blender round trip, animation, asset copies, shared references and archive reopen. Compare Desktop Play and C++ output with the preview. [PicoCalc builds](../../scene/project.cpp) average mapped RGB565 colors per triangle. Show that conversion in a separate preview. |
| Performance and lifecycle | At 2,048 triangles, run 100 preview/cancel cycles and repeated saves. Verify stable memory after warm-up, no orphan jobs, bounded history and no source mutation. |

### Audit evidence and limits

The audit used the Qt editor offscreen with isolated settings at 1440 × 930 and 920 × 680, at 100% and 150% scaling. The reported actions were exercised through Qt events, controls and an isolated Studio MCP process. All ten targeted existing test suites passed, including Studio, mesh tools, mesh MCP, MCP workflows, editor tools, ribbon, pie menus, hover help, project integrity and offline help. Those suites cover existing behavior. The proposed tools still need their own tests. The audit did not exercise a live Blender session or a physical PicoCalc.

The first implementation review should show a user opening the untextured cylinder, marking both rim loops and one wall edge, unwrapping, inspecting the checker, correcting a seam and painting the wall without consulting the manual. Record the steps and any place where the user must guess the current tool, selection or target.
