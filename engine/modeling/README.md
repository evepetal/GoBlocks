# engine/modeling: solid modelling on instances

The Model tab's Union, Intersect, Negate and Separate, working on parts in
a place. `engine/geometry` does the maths on meshes; this module turns
parts into solids and solids back into UnionOperation and friends.

| File | What it holds |
| --- | --- |
| `solid_modeling.hpp/.cpp` | `union_parts`, `intersect_parts`, `negate`, `separate`, and the mesh for any part. Start here. |
| `operation_data.hpp/.cpp` | What a solid-modelled part is made of (its geometry and source parts) and where that is kept. A union read from a file builds its geometry on first use (`docs/design/0002-lazy-union-rebuild.md`). |

## How a change flows

These functions never change the place. They build new instances and
leave parenting the result and removing the old parts to the caller, so the
editor can wrap the whole change in one undo step.

## Rules

- Its interface is `solid_modeling.hpp` and `operation_data.hpp`: the only headers other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses `engine/core` and `engine/geometry` (`modules.txt`). It does not
  include Manifold itself; `engine/geometry/solid.hpp` hides it.
- Tests: `tests/test_solid_modeling.cpp`.
- Who owns part meshes and the shape rules: `ARCHITECTURE.md` under
  "Solid modelling".
