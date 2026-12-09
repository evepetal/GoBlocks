# 0011: Picking uses each part's real shape

- **Status:** Done
- **Module:** `engine/render` (`scene.hpp/.cpp`), used by `editor`
- **Pull request:** see the PR that adds this file

## What and why

Clicking, plugin `Mouse.Target` and the surface-following drag all ask
`render::pick_part` what is under the pointer. It treated every part as its
box, so a click through the empty half of a wedge's box, past a ball inside
the corner of its box, or down a hole cut in a union selected that part
instead of what is visibly behind it, and a part dragged onto a ramp landed
on top of the ramp's box, floating above the slope. Now picking uses the
shape that is drawn.

## How it fits

- **Uses:** nothing new. `engine/render` already includes `engine/geometry`
  (the mesh type and the shape rules in `primitives.hpp`).
- **Used by:** `editor` (`viewport.cpp`, `plugin_input.cpp`) and
  `editor/tools` (`tool_controller.cpp`, `drag.cpp`), as before.
- **Public interface:** `pick_part` in `engine/render/scene.hpp` gains one
  optional output, `Vec3* hit_normal`: the unit direction the surface faces
  at the hit, in world space. Callers that do not pass it compile and
  behave as before, apart from hitting the real shape.

## How it works

All in `scene.cpp`, in each part's own frame:

- Every part is first tested against its box, as before. That is cheap and
  rejects nearly everything.
- The five plain shapes are convex, so a ray is inside one over a single
  stretch. The stretch starts as the whole ray and each surface cuts it
  down (`cut_by_plane`, `cut_by_round`); what is left starts at the hit.
  - Block: its six faces.
  - Ball: a sphere as wide as the box.
  - Cylinder: a tube around X, plus the box's two X faces as its ends.
  - Wedge: the box plus the slope's plane.
  - CornerWedge: the box plus its two leaning sides.
- A union, intersection or negation is tested against the triangles of the
  mesh it is drawn with (`nearest_triangle`), only after the ray is known
  to cross its box. The mesh is the one on screen, so a far-away union is
  picked at the detail level it is drawn at.
- The surface that set the start of the stretch gives the normal. A ray
  that starts inside a part hits it at distance 0, as before, and reports
  the way back along the ray.
- `drag.cpp` uses that normal in place of its own nearest-box-face guess
  (`surface_normal`, removed). After grid snapping it moves the group back
  onto the surface along the axis the surface faces most, because on a
  slope a snapped step sideways is also a step up or down the slope.
- `plugin_input.cpp` turns the normal into `Mouse.TargetSurface`: the box
  face that points most the same way. (From the hit point, as before, a
  point on a slope is an exact tie between two faces.)

Nothing here runs unless the pointer is used: one pick per click, and one
per pointer move while dragging or while a plugin tool is active.

## Choices made

- **A formula per shape, not the triangles of the drawn mesh for every
  part.** The round meshes are 32-sided, so a ray cast against them would
  be both slower and less exact than a sphere and a tube.
- **Loop over all of a union's triangles, no search tree.** A pick only
  loops over unions whose box the ray crosses nearer than the best hit so
  far, and a union has at most 20,000 triangles (`kTriangleLimit`), which
  the loop gets through in about 0.4 ms (measured at 21 ns a triangle in an
  optimised build). A tree can be added inside `scene.cpp` if a profile
  ever shows this.
- **An extra output on `pick_part`, not a second function.** Every caller
  wants the same hit; some also want the normal.
- **Round numbers in doubles, from the point of the ray nearest the
  centre.** The textbook quadratic loses a small ball 50,000 studs away in
  rounding error.

## How it is tested

- `tests/test_scene.cpp`: 40,000 rays at the five shapes, turned every
  which way, compared with a separate, slow ray cast over the triangles of
  `geometry::make_part_mesh` (hit or miss, distance, normal), and with what
  the definitions say (the hit lies on the sphere, the tube or an end).
  Hand-worked cases on a ball, a wedge, a corner wedge, a small ball
  50,000 studs away, and a union with a step and a hole.
- `tests/test_tools.cpp`: a part dragged onto a wedge rests exactly on the
  slope, with the grid on and off.

## Open questions

None. Known limits:

- Jointed body parts (skinned on the GPU) are still picked as their boxes.
- A ray that starts inside a union hits the inside of its far wall rather
  than the union at distance 0, because a mesh has no cheap inside test.
- A dragged group still keeps its orientation and rests its world-aligned
  box on the surface (as in note 0008), so on a slope it touches along one
  edge or corner.
