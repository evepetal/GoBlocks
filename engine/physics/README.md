# engine/physics: rigid-body physics

`PhysicsWorld` simulates the parts under one Workspace with Jolt Physics.
In the editor it never steps: it only keeps Mass, AssemblyMass and the
other derived properties current. During Play or Run only unanchored
assemblies move, and anchored parts stay static.

| File | What it holds |
| --- | --- |
| `physics_world.hpp` | The `PhysicsWorld` class: edit and run modes, `step(dt)`, PreSimulation and PostSimulation, Touched and TouchEnded signals, sleep and `wake`. Start here. |
| `physics_world.cpp` | Watching the tree, regrouping parts into bodies, applying edits, writing results back. |
| `assemblies.*` | Which parts are welded together and which is the root. No Jolt. |
| `body_builder.*` | One assembly's Jolt shape, mass, centre of mass and inertia. |
| `part_shapes.*` | One part's collision shape, including unions and MeshParts by CollisionFidelity. |
| `materials.*` | Per-material density, friction and elasticity. |
| `limits.hpp` | The values allowed into Jolt; anything else freezes the part. |
| `jolt_glue.hpp` | Jolt setup, layers, contact rules (CanCollide, CanTouch, collision groups), the touch listener, type conversions. |

## Rules

- Its interface is `physics_world.hpp`: the only header other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses `engine/core`, `engine/geometry` (for CFrame maths in
  `engine/geometry/cframe_math.hpp`), `engine/modeling` (a union's
  geometry, through `operation_data.hpp`) and Jolt (`cmake/Jolt.cmake`). Only this folder
  includes Jolt headers.
- Animation: a `Motor6D.Transform` change moves the joint's parts within
  their body (`update_pose` in `physics_world.cpp`); the collision shape
  keeps the rest pose. See `docs/design/0017-animation-playback.md`.
- Tests: `tests/test_physics.cpp`.
- How assemblies, edit and run modes, and bad values work is in
  `ARCHITECTURE.md` under "Physics".
