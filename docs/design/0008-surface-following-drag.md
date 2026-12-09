# 0008: Surface-following drag

- **Status:** Done
- **Module:** `editor` (`editor/tools/drag.cpp`)
- **Pull request:** see the PR that adds this file

## What and why

Dragging parts with the Select tool (or by pressing on a selected part)
slid them over a horizontal plane. Now they follow whatever surface is under
the pointer: drag a block over a wall and it stands against the wall, over
another part and it rests on top. This is the placement the Toolbox models
will use next.

## How it works

- `Drag::begin_free` takes the scene. It copies it once, without the dragged
  parts, so the pointer never lands on what is being moved.
- Each update picks the nearest part under the pointer (`render::pick_part`),
  finds the face it hit (`surface_normal`: nearest box face, or the radial
  direction for a ball), and puts the group's world-aligned box against that
  face. The clicked point stays under the pointer along the surface.
- Grid snapping applies along the surface only; the contact is exact.
- Over empty space, or with no scene (as the unit tests drive it), the old
  horizontal-plane drag runs.

## Limits (shortcuts)

- Rotation is not changed: parts keep their orientation, and contact is
  measured on the group's world-aligned box, so a turned part can float or
  sink slightly. Aligning to the surface can follow.
- Picking uses part boxes, so cylinders, wedges and unions count as boxes.
