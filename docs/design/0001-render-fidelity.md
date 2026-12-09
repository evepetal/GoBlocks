# 0001: RenderFidelity detail levels by distance

- **Status:** Done
- **Module:** `engine/render`, with small additions to `engine/geometry` and `engine/modeling`
- **Pull request:** the one that adds this note

## What and why

Unions, intersections and negations (`PartOperation`) have a
`RenderFidelity` property. Following the
[RenderFidelity enum page](https://create.roblox.com/docs/reference/engine/enums/RenderFidelity),
a far-away union is drawn with a simpler mesh: `Automatic` (0, the
default) is full detail under 250 studs from the camera, medium from 250
to 500 and lowest beyond; `Precise` (1) is always full detail;
`Performance` (2) "drops detail as needed". MeshPart will use the same
levels once MeshParts are drawn.

## How it fits

- **Uses:** nothing new. The render module already uses
  `engine/geometry` and `engine/modeling`.
- **Used by:** the editor's viewport, which tells the render scene where
  the camera is.
- **Public interface:**
  - `geometry::Solid::simplified(tolerance)`: the solid with detail
    smaller than `tolerance` studs merged away.
  - `modeling::mesh_for(part, tolerance)`: the existing function gains a
    tolerance, 0 meaning full detail.
  - `render::Detail` (`Full`, `Medium`, `Low`), `render::detail_for` and
    `RenderScene::set_detail_origin(position)` in `scene.hpp` and
    `render_scene.hpp`.

## How it works

1. **Which level.** `detail_for(fidelity, distance, current)` in
   `scene.cpp` is one small table. The distance is from the camera to the
   nearest point of the part's box, so a large union you stand next to is
   never coarse just because its centre is far away. To stop a part
   flickering between two levels when the camera sits on a boundary, a
   part only changes level once the distance is 10 studs past the
   boundary (in either direction).
2. **How simple.** Each level has a tolerance in studs: Medium 0.25 and
   Low 1. With the default 70 degree field of view and a 1080-pixel-tall
   view, a quarter stud is under a pixel at 250 studs and a whole stud is
   about a pixel and a half at 500, so the change is hard to see where
   each level starts. The tolerance
   is capped at a twentieth of the length of the part's size, so small
   unions keep their shape (a ball union then keeps within 15% of its
   volume at Low). `geometry::Solid::simplified` passes it to Manifold's
   `Simplify`, the same call the triangle limit already uses, which keeps
   the solid closed and keeps face colours.
3. **Kept between frames.** `MeshCache` (`scene.cpp`) keeps up to three
   meshes per union, built the first time each level is needed, and shares
   them between copies of a union as it already does for full detail. A
   level that comes out no smaller than the level above it (a union of
   flat boxes has nothing to simplify) reuses that level's mesh, so it
   costs no memory and stays in the same instanced draw.
4. **Every frame.** `RenderScene::update()` already visits every union
   once a frame; it now also measures the distance from the point set with
   `set_detail_origin` and swaps the mesh when the level changes. The
   draw lists are rebuilt only when something changed. A scene without a
   detail origin (tests, `collect_parts`) draws everything at full detail.
   Shadows use the same meshes as the camera view.

## Choices made

- Performance halves the Automatic distances (medium from 125 studs,
  lowest from 250). The docs do not say what "as needed" means; this is a
  fixed, predictable reading until we have a frame-time budget from the
  profiler to drive it.
- Manifold's `Simplify` rather than a new simplifier or library
  (meshoptimizer): it is already linked, keeps the solid watertight and
  keeps colours, and the triangle limit already relies on it.
- Simplified meshes are built on the main thread when first needed.
  Simplifying a large union can take a few milliseconds once; a
  background thread can come later if the profiler shows a hitch.
- Plain parts (Block, Ball, Cylinder, wedges) keep one mesh each: their
  meshes are already small and shared by every part.

## How it is tested

- `test_geometry`: simplifying a solid with curved faces lowers its
  triangle count and keeps its volume and bounds close; a box is
  unchanged.
- `test_scene`: the `detail_for` table, including the 10-stud margin.
- `test_render_scene`: a union switches to coarser meshes as the detail
  origin moves away and back, Precise never does, copies share each
  level, and a scene without an origin stays at full detail.

## Open questions

- What Roblox's `Performance` setting really does (flagged above).
