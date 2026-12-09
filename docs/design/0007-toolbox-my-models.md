# 0007: Toolbox My Models

- **Status:** Done
- **Module:** `editor` (`editor/toolbox.cpp`)
- **Pull request:** see the PR that adds this file

## What and why

The Toolbox already inserts built-in parts and sets materials. Its My Models
tab was a placeholder. This makes it a local library: save the selection as a
model, click it to insert it, right-click to delete it. GoBlocks has no
online store, so the Toolbox only ever shows things on this computer.

## How it works

- Models are plain `.gbm` files in `<config dir>/Models/`, so they can be
  copied or backed up by hand.
- `save_selection_as_model(name)` keeps the top-level selected objects
  (anything whose ancestor is selected travels inside it), skips the place
  and services, cleans the name to safe file characters, and writes through
  `formats::save_file`.
- Clicking a model calls `open_path`, which already inserts a model as one
  undoable step and selects it.
- The folder is re-read only when marked stale (after a save or delete).
- The search box filters model names like it does parts and materials.

## Choices made

- Inserting at the origin like parts do; placing on a surface comes with the
  surface-following drag, the next task.
- Saving over an existing name replaces it, without a prompt (undoable only
  by re-saving). Revisit if it bites.
