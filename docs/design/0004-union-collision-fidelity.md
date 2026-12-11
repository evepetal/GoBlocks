# 0004: Union collision by CollisionFidelity

- **Status:** Done
- **Module:** `engine/physics`, with additions to `engine/geometry` and `engine/modeling`
- **Pull request:** the one that adds this note

## What and why

Unions, intersections and negated parts used to collide as a box of
their Size, so a part could not fall into a notch or through a doorway
cut into a union. The
[CollisionFidelity enum](https://create.roblox.com/docs/reference/engine/enums/CollisionFidelity)
gives four documented levels: Default (a coarse convex decomposition),
Hull, Box and PreciseConvexDecomposition. Research notes:
the project research notes, section 4.

## How it fits

- **Uses:** `engine/physics` gains a `uses engine/modeling` line, to read
  a union's geometry through `operation_data.hpp` (already public).
- **Used by:** nothing new.
- **Public interface:**
  - `geometry::Solid::points()` and `geometry::Solid::convex_pieces(concavity, max_pieces)`.
  - `modeling::OperationData::collision_pieces(precise)`.
  - No change to `physics_world.hpp`.

## How it works

- `Solid::convex_pieces` (`solid.cpp`) splits greedily. It takes the
  piece whose convex hull overhangs it most and tries the planes of that
  piece's own faces that cut through it (about 32). It keeps the cut
  that leaves the least total overhang, and repeats until every piece
  is within `concavity` of its hull or there are `max_pieces`. Cuts
  along face planes make flat-faced shapes (blocks, wedges, doorways,
  notches) come apart into exact pieces. Curved faces are already flat
  facets and are convex on their own.
- Hollows need three more things (added after the first version, which
  left frames, cups, pipes and hollow boxes solid):
  - The best cut is taken even when it frees nothing. Round a hole the
    first cuts never do: one bar cut off a window frame leaves three
    bars whose hull still covers the opening. Among cuts that free the
    same, the one through the least material for the volume it splits
    off wins, which is the cut through the thin walls beside a hole.
  - A piece's hull and its cutting planes are worked out from the points
    where its surface really has a corner. A cut along a face plane
    leaves flat leftovers with no volume, and their vertices used to
    make convex halves look concave.
  - A piece with more face planes than cuts left (a round hole, the
    inside of a ball) also tries three planes through the middle of its
    overhang, one across each axis. Face planes only touch a curved
    hollow, so they cannot open it in the cuts there are.
  Bodies that a cut leaves apart become pieces of their own.
- `OperationData::collision_pieces` runs that once per level and keeps
  the result. Default uses 5% and 16 pieces, Precise uses 1% and 64.
  These numbers are our own choice. Copies of a union share the data,
  so they share the pieces.
- `part_shapes.cpp` (`operation_shape`) turns the pieces into Jolt
  convex hulls, scaled by Size / original size, inside one compound
  shape. Box is a box of Size, and Hull is the hull of all the solid's
  corners. Tunable, which the docs do not describe, acts as Default.
  Jolt allows 256 corners per hull, so a hull that has more (a ball in a
  union) is retried with a looser tolerance.
- `body_builder.cpp` tags each hull with the part's Surface, because
  contact rules look it up on the leaf shape that touched.
- Mass comes from the shape's volume, so a cut-out weighs nothing.

## Choices made

- A voxel-based decomposition like the docs describe for Default was
  turned down. The face-plane splitter is exact for the common
  flat-faced cases and needs no new library.
- Building pieces from the union's source parts was turned down. It
  needs the instance tree inside geometry, and overlapping sources would
  count their shared volume twice in the mass.
- Pieces are built lazily on first use and cached, like the solid
  itself (note 0002), so opening a place stays fast.

## How it is tested

- `tests/test_physics.cpp`, `test_union_collision_fidelity`: a cube
  dropped over a notch falls into it with Default and Precise, and lands
  on top with Hull and Box. A notched union weighs 80/96 of a plain
  block. A ball-and-rod union gets a shape and lands on the floor.

- `tests/test_solid_modeling.cpp`, `test_convex_pieces_relative_limit`:
  a small, deeply notched piece is still split when a bigger piece next
  to it already passes.
- Changing CollisionFidelity on a union already in the world rebuilds
  its body (checked through Mass).
- `tests/test_solid_modeling.cpp`, `test_convex_pieces_flat_hollows`,
  `..._round_holes` and `..._separate_bodies`: sample points sorted into
  solid and hollow from the shape's own description are looked up in the
  pieces' hulls. A doorway, frame, cup and sealed box must be exact, and
  a pipe and a holed block mostly open at Default and exact at Precise,
  both as built and turned about a skew axis.
- `tests/test_physics.cpp`, `test_hollow_union_collision`: a cube falls
  into a cup and through a frame.

## Open questions

- With more than about 32 cutting planes only every n-th is tried, so
  the one good cut can be missed and the piece left as its hull. Ranking
  the planes first would fix it if it shows up.
- Precise on a many-faceted union can take a noticeable moment on first
  Play, on the main thread. It needs a profiler zone, and maybe a
  background build. Hollow curved unions now use their whole piece
  budget, so they are the slowest: a hollow ball (1,920 triangles) took
  about 1 second at Default and 2 to 3 at Precise in an optimised build.
- A round hole at Default keeps a rim of its wall filled in, and a hollow
  ball about half its inside. Ranking planes by the overhang they could
  free, or cutting along the piece's main directions instead of the
  axes, are the next things to try.
- MeshPart can reuse `convex_pieces` once mesh import lands.
