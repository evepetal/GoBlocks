# engine/geometry: shapes as triangle meshes

Plain geometry with no instances, no GPU and no physics in it. The
renderer draws these meshes, solid modelling combines them, so a part looks
the same before and after it is unioned.

| File | What it holds |
| --- | --- |
| `mesh.hpp` | `Mesh`: the triangle mesh every part is drawn from. Start here. |
| `primitives.hpp/.cpp` | Meshes for the built-in shapes (Block, Ball, Cylinder, Wedge, CornerWedge). |
| `solid.hpp/.cpp` | Closed solids and the boolean operations behind Union, Intersect and Negate. |
| `cframe_math.hpp` | Small CFrame helpers: turning points between a CFrame's space and its parent's. |

## Rules

- Its interface is `mesh.hpp`, `primitives.hpp`, `solid.hpp`, `cframe_math.hpp`: the only headers other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses `engine/core` (only `value.hpp`, for the CFrame and Vector3 types)
  and Manifold (`modules.txt`).
- Only `solid.cpp` includes Manifold. `solid.hpp` hides it, so the library
  could be swapped without touching any caller.
- Tests: `tests/test_geometry.cpp`.
