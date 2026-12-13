# C++ scene editor help

When a change affects how a user completes a task in the C++ scene editor, update the matching HTML article in `help/` in the same change. Use the labels shown in the editor. Give a short, numbered example and describe the result the user should see. Refresh any affected screenshot from the actual editor using a sample scene.

New articles go directly in `help/` with a numbered filename, a descriptive HTML title and a heading. The reader uses filename order for Contents and indexes titles and article text for search. Link new tasks from `help/00-start.html`. Use relative links and store PNG screenshots in `help/images/` so the guide works offline. Check affected links, images and search terms after building.
