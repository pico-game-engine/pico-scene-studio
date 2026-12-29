# Check the editor design before implementation

Before adding or changing any UI, read the relevant workspace and ribbon help, inspect the closest existing tool in code and in the running editor, and identify which shared components, actions, gestures and draft lifecycle to reuse. Include this comparison in the implementation plan and review. Check every entry point, including secondary tools and shortcuts.

Keep creative work inside the main editor. Use integrated workspaces for dedicated editors, resizable and detachable docks for supporting tools, and inline controls or the inspector for properties. Reuse an existing workspace or dock where it fits. Do not introduce modal editors, stacked dialogs or blocking prompts for routine input, search, validation or navigation. Reserve modal confirmation for decisions that must block an action, such as discarding unsaved work or destructive changes.

Hiding a panel or switching tools must preserve drafts. Pause hidden playback, restore focus on return, and validate the original target before Apply. Test switching, hiding, reopening, cancelling and applying in the running editor, including a changed target, keyboard access, narrow layouts and display scaling. Check that the canvas and other tools stay usable throughout.

# Game presets and examples

Keep New Game presets and new levels empty. Include only the settings and start coordinates the engine needs. Put authored artwork, maps, characters, rules and demonstration content in Examples. Verify both the saved project and first frame of Play, including levels added to another game type.

# Direct access to editors

When an item has a dedicated editor, offer a clearly named right-click shortcut on the item wherever it appears. Open the exact item, clip, layer or rule the user clicked, even if a different item was selected. Reuse the same action, validation, Undo, Apply and Cancel behavior as the normal editor entry point. Keep existing menu commands available. Support the Menu key or Shift+F10 for keyboard access.

Preserve established canvas gestures such as erase, disconnect and camera movement. In those areas use the existing modified context gesture or an adjacent visible control and explain it in the tooltip and help. For ambiguous targets, offer named choices. Never silently change, insert or overwrite data just to open an editor.

When adding a workspace, item type or editor, audit its entry points in lists, browsers, inspectors, graphs, search results and canvases. Test right-click on a previously unselected item, keyboard access, cancellation and applying a change to the intended item. Document exceptions.

# Responsive editor toolbars

Group commands by task and keep common editor entry points visible as space shrinks. Keep every applicable command reachable at the minimum window width, including menus, layer selectors and contextual tools. Give icon-only buttons a recognizable icon, a tooltip and an accessible name. Retain the label if there is no icon. Reuse shared actions for overflow, key tips, command search and pins. Make frequent commands pinnable. Check narrow and wide layouts, F10 navigation and display scaling in the running editor.

Make toolbar buttons for panels checkable. Highlight the open panel, hide it on a second click and synchronize every copy when a panel closes, opens elsewhere or is restored. For a shared dock, switch to a different requested tab and hide the dock only when the active shortcut is pressed again. Keep direct links to items and commands that perform work as open or run actions.

# Removing items

Pair Add with a visible, clearly named removal control in the same workspace. Keep it reachable in narrow docks, by keyboard and in item menus. Explain protected items. Target the exact selection, separate removing one use from deleting its source, and review dependent changes before applying them. Preserve Undo and shared references. Check cancellation, invalid targets, saved projects and MCP parity.

# Construction Kit

For references to existing items, show human-readable names and compatible choices on the node and in Properties. Keep serialized values behind Advanced. Preserve the exact identity when names repeat and keep opening or dismissing a selector free of edits.

Define scene operations in the runtime vocabulary and put editor defaults, descriptions and eligibility in the shared catalog. Generate menus, compatible wire choices, outcome pickers, library results and MCP listings from those definitions. Share graph commands between the editor and MCP. Keep older scene and preset formats behind the loading functions. Test both a rules-only scene and a saved layout when changing graph persistence.

# Editor and MCP feature parity

Whenever an editor capability is added or changed, ship its visual control and a discoverable MCP operation together. Route both through the same command, validation and state changes. A client must be able to complete the task from structured inputs and inspect the result without driving a dialog. Extend an existing tool when it already represents the operation.

Document the tool mapping and test the same workflow through the editor and MCP, including invalid input, preview or cancellation, and Undo where supported. Keep device access and irreversible writes explicit. Never grant extra privileges just to reach parity.

# C++ scene editor help

When a change affects how a user completes a task in the C++ scene editor, update the matching HTML article in `help/` in the same change. Use the labels shown in the editor. Give a short, numbered example and describe the result the user should see. Refresh any affected screenshot from the actual editor using a sample scene.

New articles go directly in `help/` with a numbered filename, a descriptive HTML title and a heading. The reader uses filename order for Contents and indexes titles and article text for search. Link new tasks from `help/00-start.html`. Use relative links and store PNG screenshots in `help/images/` so the guide works offline. Check affected links, images and search terms after building.
