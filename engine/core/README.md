# engine/core: the object model

Everything in a place is an **Instance** in a tree. This module holds that
tree and the types around it. Every other module builds on it, and it uses
no other module and no third-party library, so it can be read, built and
tested on its own.

| File | What it holds |
| --- | --- |
| `value.hpp/.cpp` | `Value`: every property type (numbers, strings, Vector3, CFrame, Color3, enums, instance references) and how to compare them. |
| `reflection.hpp/.cpp` | Looking up classes, properties, enums and script globals. The tables come from `api/*.gbapi` (see below). |
| `api_types.hpp` | The shapes of the class database: `ClassInfo`, `PropInfo`, `EnumInfo`, flags. |
| `instance.hpp/.cpp` | `Instance`: a node of the tree, its properties, parent and children, and its change events. |
| `attributes.cpp` | Custom attributes on instances. |
| `lighting.hpp/.cpp` | Lighting's clock (ClockTime and TimeOfDay, which `instance.cpp` keeps in step) and the sun and moon directions, as measured in Studio. |
| `tags.cpp` | Instance tags (kept in the hidden Tags property) and the signal that reports tag changes up the tree. |
| `clone.cpp` | `Instance::clone`: copying a subtree, as Clone() does. |
| `signal.hpp` | `Signal` and `Connection`: the event type behind Changed, ChildAdded and friends. |
| `error.hpp` | `Error`, the base of every exception the engine throws. |
| `collision_groups.hpp/.cpp` | `CollisionGroups`: the 32 collision groups kept on Workspace, which pairs collide, and the script edits to them. |

Linked properties: `BrickColor` and `Color` mirror each other, and on
parts and attachments `CFrame`, `Position` and `Orientation` are three
views of one transform (`Instance::update_pose_links`), so a plugin that
sets `part.Position` really moves the part and undo records it. When X is
90 or -90 degrees, Y and Z turn about the same axis, so `Orientation`
reports Z as 0 and puts the whole turn in Y (`orientation_of` in
`instance.cpp` explains the maths).

## Where the class tables come from

The list of classes, properties and enums is not written in C++. It lives
in `api/classes.gbapi`, `enums.gbapi` and `globals.gbapi`, plain text files
you can read and edit. The shapes of that data (`ClassInfo`, `PropInfo`,
`EnumInfo`...) are written by hand in `api_types.hpp`. At build time
`tools/gen_api.py` checks the `.gbapi` files and writes only the data into
`reflection.gen.hpp` in the build folder. `reflection.cpp` is the one file
that includes it; everything else asks `Reflection`. So editing a `.gbapi`
file recompiles one file, and to see what a class has you read its `.gbapi`
entry or run `goblocks --class Part`.

## Rules

- Its interface is `value.hpp`, `instance.hpp`, `reflection.hpp`, `api_types.hpp`, `signal.hpp`, `error.hpp`, `brickcolor.hpp`, `instance_id.hpp`, `preserved.hpp`, `collision_groups.hpp`, `lighting.hpp`: the only headers other modules may include (the `public` line in `modules.txt`). Everything else here is private and can change freely.
- Uses nothing else in GoBlocks (`modules.txt`).
- Tests: `tests/test_properties.cpp`, `tests/test_signals.cpp`.
- More detail on how instances, signals and attributes behave is in
  `ARCHITECTURE.md` under "The object model".
