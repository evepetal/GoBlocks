# 0006: Explorer selection and drag to reparent

- **Status:** Done
- **Module:** `editor` (`editor/explorer.cpp`)
- **Pull request:** see the PR that adds this file

## What and why

The Explorer already shows the tree, filters it with a search box and lets
one row be dragged onto another. Studio's Explorer also moves several
objects at once, selects a range with Shift, and opens the tree to a part
you click in the 3D view. This adds those, so the plan's "Explorer panel
with search and drag to reparent" is complete.

## How it fits

Nothing outside `editor/`. No header another module includes changes, and
no new dependency.

## How it works

- **Drop:** `Editor::drag_movers(dragged, target)` decides what a drop
  moves. Dragging a selected row moves the whole selection, otherwise just
  that row. It leaves out services, anything that would end up inside
  itself, anything already a child of the target, and rows whose ancestor is
  also moving (they travel with it). The drop re-parents them and closes one
  undo step.
- **Shift-click:** the row clicked is remembered; once every row of the
  frame is drawn (`explorer_rows_`), the rows between the last plain click
  (`explorer_anchor_`) and it are selected. Only visible rows count, so a
  search narrows the range.
- **Reveal:** when `selection_` differs from what the Explorer last saw,
  the newest selected instance is opened to and scrolled into view.

The stored `Instance*` members are only compared, never followed, except
`explorer_reveal_`, which lives for one frame.

## Choices made

- Drop only onto a row (make it the parent), not between rows: sibling
  order is not editable in Studio's Explorer either.
- Range select uses drawn rows, not the tree, so a collapsed branch is not
  selected by accident.

## How it is tested

`editor_headless` (`self_test.cpp`) checks `drag_movers` for a single row,
nesting into itself, a row already under the target, services, and a mixed
selection.

## Open questions

None.
